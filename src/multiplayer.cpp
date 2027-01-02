// Cross-platform lobby server and connections (Winsock2 + POSIX).
//
// In-process mode (Windows, Linux/Wine, macOS, Android, iOS):
//   The game believes it talks to SEGA's servers, but its gatekeeper address is redirected to a loopback port served here.
//   LAN:    TCP and UDP 27890. A joining client broadcasts the 4-letter code and the host holding that lobby answers.
//   Online: TCP 27891, open only while the host enables Online. Peers authenticate via HMAC-SHA256 over a fresh challenge.
// Dedicated server mode (ccr-universe-server):
//   Serves HTTP + WebSocket directly on a single TCP port for Windows, Linux, macOS, Android, and iOS clients,
//   with optional UPnP + NAT-PMP port mapping, LAN broadcast replies, connection/IP/room limits, and desync logging.
// Wire format matches tools/lan_protocol.py and tools/lan_server.py.
#include "multiplayer.h"
#include "profanity.h"

#ifdef CCR_STANDALONE_MP
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
static bool g_mp_quiet = false;
static void mp_log(const char* fmt, ...) {
  if (g_mp_quiet) return;
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
#ifdef __ANDROID__
  __android_log_print(ANDROID_LOG_INFO, "CcrReUnited", "%s", buf);
#else
  fprintf(stderr, "[ccr-mp] %s\n", buf);
  fflush(stderr);
#endif
}
#define rt_log mp_log
#else
#include "rt.h"
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <ws2tcpip.h>
#include <bcrypt.h>
#ifndef CCR_STANDALONE_MP
#include <mmsystem.h>
#include <shlobj.h>
#endif
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 28)
#include <sys/random.h>
#endif
#endif

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using s64 = int64_t;
using std::string;
using Clock = uint64_t;

constexpr int kLanPort = 27890;
constexpr int kSteps = 3;
constexpr int kFps = 60 / kSteps;
constexpr u32 kPlaceArrow = 0xD09CD371;  // GameModeBattle.ProcessQueue compares the gameplay id

std::atomic<bool> g_dedicated_stop{false};
std::atomic<bool> g_host_left{false};
std::atomic<bool> g_incompatible{false};
bool g_dedicated = false;
MpServerConfig g_cfg;

Clock now() {
  return (Clock)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

u64 epoch_ms() {
  return (u64)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// The save folder is UTF-8, which fopen() does not accept on Windows (a user name with an accent is enough to fail).
#ifdef _WIN32
std::wstring wide_path(const string& path) {
  std::wstring w(path.size() + 1, L'\0');
  int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], (int)w.size());
  w.resize(n > 0 ? n - 1 : 0);
  return w;
}
FILE* open_saved(const string& path, bool write) { return _wfopen(wide_path(path).c_str(), write ? L"wb" : L"rb"); }
void remove_saved(const string& path) { _wremove(wide_path(path).c_str()); }
#else
FILE* open_saved(const string& path, bool write) { return fopen(path.c_str(), write ? "wb" : "rb"); }
void remove_saved(const string& path) { ::remove(path.c_str()); }
#endif

#ifdef CCR_TEST
const char* test_env(const char* n) { return getenv(n); }
#else
const char* test_env(const char*) { return nullptr; }
#endif
bool loopback_only() {
  if (g_dedicated) return g_cfg.local_only;
  static bool b = test_env("CCR_NET_LOOPBACK") != nullptr;
  return b;
}

// ---------------------------------------------------------------- platform sockets
#ifdef _WIN32
using Sock = SOCKET;
using PollFd = WSAPOLLFD;
using SockLen = int;
constexpr Sock kBadSock = INVALID_SOCKET;
constexpr short kPollIn = POLLRDNORM;
constexpr short kPollOut = POLLWRNORM;
constexpr int kShutWr = SD_SEND;
constexpr int kSendFlags = 0;
bool sock_init() {
  static bool ok = [] {
    WSADATA w;
    return WSAStartup(MAKEWORD(2, 2), &w) == 0;
  }();
  return ok;
}
void sock_close(Sock s) { closesocket(s); }
int sock_err() { return WSAGetLastError(); }
bool sock_wouldblock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool sock_inprogress() {
  int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
bool sock_connreset() { return WSAGetLastError() == WSAECONNRESET; }
void sock_nonblock(Sock s) {
  u_long y = 1;
  ioctlsocket(s, FIONBIO, &y);
}
void sock_nosigpipe(Sock) {}
int sock_poll(PollFd* fds, size_t n, int timeout_ms) {
  return WSAPoll(fds, (ULONG)n, timeout_ms);
}
#else
using Sock = int;
using PollFd = struct pollfd;
using SockLen = socklen_t;
constexpr Sock kBadSock = -1;
constexpr short kPollIn = POLLIN;
constexpr short kPollOut = POLLOUT;
constexpr int kShutWr = SHUT_WR;
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif
bool sock_init() { return true; }
void sock_close(Sock s) { close(s); }
int sock_err() { return errno; }
bool sock_wouldblock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool sock_inprogress() { return errno == EINPROGRESS || errno == EAGAIN || errno == EWOULDBLOCK; }
bool sock_connreset() { return false; }
void sock_nonblock(Sock s) {
  int fl = fcntl(s, F_GETFL, 0);
  if (fl >= 0) fcntl(s, F_SETFL, fl | O_NONBLOCK);
}
void sock_nosigpipe(Sock s) {
#ifdef SO_NOSIGPIPE
  int y = 1;
  setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &y, sizeof y);
#else
  (void)s;
#endif
}
int sock_poll(PollFd* fds, size_t n, int timeout_ms) {
  return poll(fds, (nfds_t)n, timeout_ms);
}
#endif

void sock_nodelay(Sock s) {
  int y = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&y, sizeof y);
}

// ---------------------------------------------------------------- self-contained crypto (FIPS 180-4 SHA-1/SHA-256, RFC 2104 HMAC-SHA256)
u32 rotl32(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
u32 rotr32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }

string sha1_raw(const string& msg) {
  u32 h0 = 0x67452301u, h1 = 0xEFCDAB89u, h2 = 0x98BADCFEu, h3 = 0x10325476u, h4 = 0xC3D2E1F0u;
  string p = msg;
  u64 bit_len = (u64)msg.size() * 8;
  p.push_back((char)0x80);
  while ((p.size() % 64) != 56) p.push_back(0);
  for (int i = 7; i >= 0; --i) p.push_back((char)(bit_len >> (i * 8)));

  for (size_t off = 0; off < p.size(); off += 64) {
    u32 w[80];
    for (int i = 0; i < 16; ++i) {
      const u8* q = (const u8*)p.data() + off + i * 4;
      w[i] = (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | (u32)q[3];
    }
    for (int i = 16; i < 80; ++i) w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    u32 a = h0, b = h1, c = h2, d = h3, e = h4;
    for (int i = 0; i < 80; ++i) {
      u32 f = 0, k = 0;
      if (i < 20) f = (b & c) | ((~b) & d), k = 0x5A827999u;
      else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1u;
      else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDCu;
      else f = b ^ c ^ d, k = 0xCA62C1D6u;
      u32 t = rotl32(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = rotl32(b, 30);
      b = a;
      a = t;
    }
    h0 += a;
    h1 += b;
    h2 += c;
    h3 += d;
    h4 += e;
  }
  string out(20, 0);
  u32 hs[5] = {h0, h1, h2, h3, h4};
  for (int i = 0; i < 5; ++i) {
    out[i * 4 + 0] = (char)(hs[i] >> 24);
    out[i * 4 + 1] = (char)(hs[i] >> 16);
    out[i * 4 + 2] = (char)(hs[i] >> 8);
    out[i * 4 + 3] = (char)(hs[i]);
  }
  return out;
}

string sha256_raw(const string& msg) {
  static constexpr u32 K[64] = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
      0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
      0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
      0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
      0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
      0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  u32 h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  string p = msg;
  u64 bit_len = (u64)msg.size() * 8;
  p.push_back((char)0x80);
  while ((p.size() % 64) != 56) p.push_back(0);
  for (int i = 7; i >= 0; --i) p.push_back((char)(bit_len >> (i * 8)));

  for (size_t off = 0; off < p.size(); off += 64) {
    u32 w[64];
    for (int i = 0; i < 16; ++i) {
      const u8* q = (const u8*)p.data() + off + i * 4;
      w[i] = (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | (u32)q[3];
    }
    for (int i = 16; i < 64; ++i) {
      u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
      u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      u32 S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
      u32 ch = (e & f) ^ ((~e) & g);
      u32 t1 = hh + S1 + ch + K[i] + w[i];
      u32 S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
      u32 maj = (a & b) ^ (a & c) ^ (b & c);
      u32 t2 = S0 + maj;
      hh = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  string out(32, 0);
  for (int i = 0; i < 8; ++i) {
    out[i * 4 + 0] = (char)(h[i] >> 24);
    out[i * 4 + 1] = (char)(h[i] >> 16);
    out[i * 4 + 2] = (char)(h[i] >> 8);
    out[i * 4 + 3] = (char)(h[i]);
  }
  return out;
}

string hmac_sha256(const string& key, const string& data) {
  string k = key.size() > 64 ? sha256_raw(key) : key;
  k.resize(64, 0);
  string ipad(64, 0x36), opad(64, 0x5c);
  for (size_t i = 0; i < 64; ++i) {
    ipad[i] ^= k[i];
    opad[i] ^= k[i];
  }
  return sha256_raw(opad + sha256_raw(ipad + data));
}

string random_bytes(size_t n) {
  string s(n, 0);
#ifdef _WIN32
  if (BCryptGenRandom(nullptr, (PUCHAR)s.data(), (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) {
    rt_log("multiplayer: no random numbers");
    abort();
  }
#elif defined(__APPLE__)
  arc4random_buf(s.data(), n);
#else
  size_t got = 0;
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 28)
  while (got < n) {
    ssize_t r = getrandom(s.data() + got, n - got, 0);
    if (r > 0) got += (size_t)r;
    else if (errno != EINTR) break;
  }
#endif
  if (got < n) {
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f || fread(s.data() + got, 1, n - got, f) != n - got) {
      if (f) fclose(f);
      rt_log("multiplayer: no random numbers");
      abort();
    }
    fclose(f);
  }
#endif
  return s;
}

bool same(const string& a, const string& b) {
  u8 d = a.size() != b.size();
  for (size_t i = 0; i < a.size() && i < b.size(); i++) d |= (u8)(a[i] ^ b[i]);
  return !d;
}

string hex(const string& s) {
  string r;
  char b[3];
  for (u8 c : s) {
    snprintf(b, 3, "%02x", c);
    r += b;
  }
  return r;
}

string base64(const string& s) {
  const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  string r;
  for (size_t i = 0; i < s.size(); i += 3) {
    u32 v = (u32)(u8)s[i] << 16 | (i + 1 < s.size() ? (u32)(u8)s[i + 1] << 8 : 0) |
            (i + 2 < s.size() ? (u32)(u8)s[i + 2] : 0);
    for (int j = 0; j < 4; j++) r += i + j > s.size() ? '=' : t[(v >> (18 - 6 * j)) & 63];
  }
  return r;
}

std::mt19937& rng() {
  static std::mt19937 g([] {
    string s = random_bytes(4);
    u32 v = 0;
    memcpy(&v, s.data(), 4);
    return v;
  }());
  return g;
}

// ---------------------------------------------------------------- the game's message format (see tools/lan_protocol.py)
struct Bad {
  const char* why;
};
struct V {
  bool set = false;
  u64 n = 0;
  float f = 0;
  string s;
  std::vector<V> a;
};
V U(u64 n) {
  V v;
  v.set = true;
  v.n = n;
  return v;
}
V B(bool b) {
  V v;
  v.set = b;
  return v;
}
V S(string s) {
  V v;
  v.set = true;
  v.s = std::move(s);
  return v;
}
V A(std::vector<V> a) {
  V v;
  v.set = true;
  v.a = std::move(a);
  return v;
}
using Kinds = std::vector<string>;
const Kinds& kinds(const string& name) {
  static const std::map<string, Kinds> all = [] {
    const std::pair<const char*, const char*> t[] = {
        {"Definitions", "*Pack *BonusDef Rules *Region"}, {"Pack", "*Level z u"}, {"Level", "s s"},
        {"BonusDef", "z f f b b b *Odds"}, {"Odds", "u *f"}, {"Rules", "u u u f u z u"}, {"Region", "z s s"},
        {"JoinRequest", "*Ping s"}, {"Ping", "s u"}, {"LoginResult", "Error s z"},
        {"LobbyResult", "Error s s s"}, {"MatchResult", "Error s s s s s"}, {"Error", "z u s s z"},
        {"LobbyJoin", "s DevJoin s *s"}, {"DevJoin", "s s"}, {"LobbyDetails", "s Settings *Player *Team u u"},
        {"Settings", "u u b"}, {"Player", "u s u b *s b"}, {"Team", "u *u u"}, {"LobbySettingsUpdate", "Settings"},
        {"LobbyTeamUpdate", "*Team"}, {"LobbyPlayerJoin", "Player u"}, {"LobbyPlayerUpdate", "Player"},
        {"LobbyPlayerLeave", "u"}, {"LobbyPlayerKick", "u"}, {"LobbyHostChange", "u"}, {"LobbyStartGame", ""},
        {"BattleLoad", "s"}, {"BattleReady", ""}, {"BattleStart", "u u u u"},
        {"BattleServerUpdate", "u *Command u *Bonus *u"}, {"BattleClientUpdate", "u *Command *Activate"},
        {"Command", "u u u u u u"}, {"Activate", "u *Score u"}, {"Bonus", "u u u u u b u"},
        {"BattleServerSynchronise", ""}, {"BattleClientSynchronise", ""}, {"BattleFinish", ""},
        {"BattleScores", "*Score"}, {"Score", "u u"}, {"BattleResult", "*Score *Score b"}};
    std::map<string, Kinds> m;
    for (auto& [n, k] : t) {
      Kinds& v = m[n];
      for (const char* p = k; *p;) {
        size_t l = strcspn(p, " ");
        v.emplace_back(p, l);
        p += l + (p[l] == ' ');
      }
    }
    return m;
  }();
  return all.at(name);
}
const std::map<string, int>& ids() {
  static const std::map<string, int> m = {
      {"LobbyJoin", -48401920}, {"LobbyDetails", -139057748}, {"LobbySettingsUpdate", 1410661410},
      {"LobbyTeamUpdate", 1567066588}, {"LobbyPlayerJoin", 810135553}, {"LobbyPlayerUpdate", 1466872288},
      {"LobbyPlayerLeave", -654059840}, {"LobbyPlayerKick", 810159389}, {"LobbyHostChange", 1436169166},
      {"LobbyStartGame", -647134114}, {"BattleLoad", -248034850}, {"BattleReady", 906097579},
      {"BattleStart", 907468394}, {"BattleServerUpdate", 227910372}, {"BattleClientUpdate", 1179836780},
      {"BattleServerSynchronise", -962669764}, {"BattleClientSynchronise", 814442932},
      {"BattleFinish", 1979757451}, {"BattleScores", -1948533991}, {"BattleResult", -1975193835}};
  return m;
}
string varint(u64 n) {
  string r;
  for (; n >= 128; n >>= 7) r += (char)(128 | (n & 127));
  return r += (char)n;
}
string encode(const string& name, const std::vector<V>& f);
string enc(const string& k, const V& v, bool element) {
  if (k == "u") return varint(v.n);
  if (k == "z") return varint((v.n << 1) ^ (u64)((s64)v.n >> 63));
  if (k == "b") return "";
  if (k == "s") return varint(v.s.size() + 1) + v.s;
  if (k == "f") return string((const char*)&v.f, 4);
  if (k[0] == '*') {
    string r = varint(v.a.size()), sub = k.substr(1);
    for (auto& e : v.a) r += enc(sub, e, true);
    return r;
  }
  string d = encode(k, v.a);
  return varint(d.size() + element) + d;
}
string encode(const string& name, const std::vector<V>& f) {
  auto& k = kinds(name);
  string r;
  for (size_t i = 0; i < f.size(); i++)
    if (f[i].set) r += varint(i) + enc(k[i], f[i], false);
  return r;
}
string packet(const string& name, const std::vector<V>& f) { return varint((u32)ids().at(name)) + encode(name, f); }

struct Reader {
  std::string_view d;
  size_t p = 0;
  std::string_view take(u64 n) {
    if (n > d.size() - p) throw Bad{"truncated field"};
    p += n;
    return d.substr(p - n, n);
  }
  u64 number() {
    u64 n = 0;
    for (int s = 0; s < 64; s += 7) {
      u8 x = (u8)take(1)[0];
      n |= (u64)(x & 127) << s;
      if (x < 128) return n;
    }
    throw Bad{"oversized number"};
  }
  V value(const string& k, bool element = false) {
    V v;
    v.set = true;
    if (k == "u") v.n = number();
    else if (k == "z") {
      u64 n = number();
      v.n = (n >> 1) ^ (0ull - (n & 1));
    } else if (k == "b") {
    } else if (k == "s") {
      u64 n = number();
      if (n) v.s = take(n - 1);
      else v.set = false;
    } else if (k == "f") {
      memcpy(&v.f, take(4).data(), 4);
    } else if (k[0] == '*') {
      u64 n = number();
      if (n > 1024) throw Bad{"oversized array"};
      string sub = k.substr(1);
      while (n--) v.a.push_back(value(sub, true));
    } else {
      u64 n = number();
      if (element && !n--) throw Bad{"null element"};
      v.a = Reader{take(n)}.message(k);
    }
    return v;
  }
  std::vector<V> message(const string& name) {
    auto& k = kinds(name);
    std::vector<V> f(k.size());
    while (p < d.size()) {
      u64 i = number();
      if (i >= k.size()) throw Bad{"unknown field"};
      f[i] = value(k[i]);
    }
    return f;
  }
};

// ---------------------------------------------------------------- rules (canonical hash ignores cloud regions for Mac 1.2.1 <-> iOS 1.3.0 cross-play)
struct Bonus {
  u32 kind;
  float low, high;
  bool enabled, pause;
  std::vector<std::pair<u64, std::vector<float>>> odds;
};
struct Rules {
  std::map<u64, std::vector<string>> packs;
  std::vector<Bonus> bonuses;
  u64 seconds = 0, memory = 0;
  float spin = 0;
  string tag;
} g_rules;

bool load_rules(const char* explicit_path = nullptr, uint32_t override_seconds = 0) {
  g_rules = Rules{};
  FILE* f = nullptr;
  const char* env_defs = test_env("CCR_DEFS");
  if (explicit_path && *explicit_path) {
    f = fopen(explicit_path, "rb");
  } else if (env_defs && *env_defs) {
    f = fopen(env_defs, "rb");
  } else {
#ifdef _WIN32
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring path = exe;
    size_t dot = path.rfind(L'.');
    if (dot != std::wstring::npos) {
      path = path.substr(0, dot) + L"_Data\\StreamingAssets\\Game Definitions\\game_definitions.bytes";
      f = _wfopen(path.c_str(), L"rb");
    }
#endif
  }
  if (!f) {
    rt_log("multiplayer: game definitions not found%s%s", explicit_path ? ": " : "", explicit_path ? explicit_path : "");
    return false;
  }
  string d;
  char b[4096];
  for (size_t n; d.size() < (1 << 20) && (n = fread(b, 1, sizeof b, f));) d.append(b, n);
  fclose(f);
  try {
    auto m = Reader{d}.message("Definitions");
    for (auto& p : m[0].a) {
      if (p.a.size() < 3) throw Bad{"pack entry"};
      auto& v = g_rules.packs[p.a[2].n];
      for (auto& l : p.a[0].a) {
        if (l.a.empty()) throw Bad{"level entry"};
        v.push_back(l.a[0].s);
      }
    }
    for (auto& x : m[1].a) {
      if (x.a.size() < 7) throw Bad{"bonus entry"};
      Bonus o{(u32)x.a[0].n, x.a[1].f, x.a[2].f, x.a[3].set, x.a[4].set, {}};
      for (auto& r : x.a[6].a) {
        if (r.a.size() < 2) throw Bad{"bonus odds"};
        std::vector<float> w;
        for (auto& e : r.a[1].a) w.push_back(e.f);
        if (w.size() < 4) throw Bad{"bonus odds"};
        o.odds.push_back({r.a[0].n, w});
      }
      if (o.odds.empty()) throw Bad{"bonus odds"};
      g_rules.bonuses.push_back(o);
    }
    auto& r = m[2].a;
    g_rules.seconds = r.at(2).n;
    g_rules.spin = r.at(3).f;
    g_rules.memory = r.at(4).n;
    for (auto& [i, v] : g_rules.packs)
      if (v.empty()) throw Bad{"empty map pack"};
    if (g_rules.packs.empty() || !g_rules.seconds) throw Bad{"no maps"};

    // Canonical gameplay tag hashes only packs, bonuses, and rules (fields 0..2), ignoring edition-specific cloud regions (field 3).
    string canon = encode("Definitions", {m[0], m[1], m[2]});
    g_rules.tag = "1" + hex(sha256_raw(canon).substr(0, 4));
  } catch (const Bad& e) {
    rt_log("multiplayer: cannot read the game definitions: %s", e.why);
    return false;
  } catch (const std::exception& e) {
    rt_log("multiplayer: cannot read the game definitions: %s", e.what());
    return false;
  }
  if (override_seconds > 0) g_rules.seconds = override_seconds;
  else if (const char* s = test_env("CCR_SECONDS")) {
    int v = atoi(s);
    if (v > 0) g_rules.seconds = (u64)v;
  }
  return true;
}

// ---------------------------------------------------------------- connections
struct Lobby;
struct Remote {
  sockaddr_in to{};
  string key;
};
enum class K { Http, Wait, Ws, Prove, Dial, Challenge, Fetch, Pipe };
struct Conn {
  Sock s = kBadSock;
  K k = K::Http;
  string in, out, held, nonce, kind, req_host;
  Clock until = 0;
  u32 peer_ip = 0;
  bool local = false, internet = false, finish = false, dead = false, ready = true, stream = false, saw_close = false;
  Conn* peer = nullptr;
  std::shared_ptr<Lobby> room;
  int index = -1;
  Remote to;
};
std::list<std::unique_ptr<Conn>> g_conns;
u16 g_port = 0;

void ws_send(Conn* c, const string& data, int op = 2) {
  if (c->dead || c->finish) return;
  string h(1, (char)(128 | op));
  size_t n = data.size();
  if (n < 126) h += (char)n;
  else if (n < 65536) {
    h += (char)126;
    h += (char)(n >> 8);
    h += (char)n;
  } else {
    return;
  }
  c->out += h + data;
  if (c->out.size() > (1 << 20)) c->dead = true;
}

string sanitize_host(string h) {
  string out;
  for (char ch : h) {
    unsigned char uc = (unsigned char)ch;
    if (isalnum(uc) || ch == '.' || ch == ':' || ch == '-' || ch == '[' || ch == ']') {
      out.push_back(ch);
      if (out.size() >= 128) break;
    }
  }
  return out;
}

string url_base_for(Conn* c) {
  if (!g_dedicated) return "127.0.0.1:" + std::to_string(g_port);
  if (!g_cfg.public_url.empty()) {
    string u = g_cfg.public_url;
    size_t pos = u.find("://");
    if (pos != string::npos) u = u.substr(pos + 3);
    while (!u.empty() && u.back() == '/') u.pop_back();
    if (!u.empty()) return u;
  }
  if (c && !c->req_host.empty()) return c->req_host;
  return "127.0.0.1:" + std::to_string(g_port);
}

// ---------------------------------------------------------------- lobbies
struct Player {
  u64 id;
  string name;
  u64 status;
  bool host;
  V custom;
  bool cpu;
  V v() const { return A({U(id), S(name), U(status), B(host), custom, B(cpu)}); }
};
struct Team {
  u64 id;
  std::vector<u64> members;
  u64 size;
  V v() const {
    std::vector<V> m;
    for (u64 i : members) m.push_back(U(i));
    return A({U(id), A(m), U(size)});
  }
};
std::map<string, std::shared_ptr<Lobby>> g_rooms;
std::mutex g_level_mu;
string g_level;  // mp_play_level
struct Ticket {
  std::shared_ptr<Lobby> room;
  Clock until;
  string name;
};
std::map<string, Ticket> g_tickets;
struct AuthSession {
  string name;
  Clock until;
};
std::map<string, AuthSession> g_sessions;

string sanitize_player_name(const string& raw) {
  string s = raw;
  if (s.rfind("T:", 0) == 0) s.erase(0, 2);
  string out;
  out.reserve(24);
  for (unsigned char ch : s) {
    if (ch < 0x20 || ch == 0x7f || ch == ',' || ch == '|') continue;
    out.push_back((char)ch);
    if (out.size() >= 24) break;
  }
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  while (!out.empty() && out.back() == ' ') out.pop_back();
  if (profanity_contains(out)) return "";
  return out;
}

// Parse LoginRequest -> field 0 (Identity) -> field 0 (PlayerName) or field 1 (PlayerId).
// Tolerant of unknown higher fields (e.g. Signature/Salt bytes) and empty bodies.
string parse_login_name(const string& body) {
  if (body.empty()) return "";
  try {
    Reader r{body};
    while (r.p < r.d.size()) {
      u64 field = r.number();
      if (field == 0) {
        u64 len = r.number();
        Reader ir{r.take(len)};
        string pname, pid;
        while (ir.p < ir.d.size()) {
          u64 f = ir.number();
          if (f == 0 || f == 1 || f == 2 || f == 6) {
            u64 sl = ir.number();
            string sv = sl ? string(ir.take(sl - 1)) : "";
            if (f == 0) pname = std::move(sv);
            else if (f == 1) pid = std::move(sv);
          } else if (f == 3) {
            (void)ir.number();
          } else if (f == 4 || f == 5) {
            u64 bl = ir.number();
            if (bl) (void)ir.take(bl - 1);
          } else {
            break;
          }
        }
        return sanitize_player_name(!pname.empty() ? pname : pid);
      } else if (field == 1) {
        (void)r.number();
      } else {
        break;
      }
    }
  } catch (const Bad&) {
  }
  return "";
}

string fmt_scores(const std::map<u64, u64>& m) {
  string s;
  for (auto& [t, n] : m) {
    if (!s.empty()) s += ',';
    s += std::to_string(t) + '=' + std::to_string(n);
  }
  return s;
}

struct Lobby {
  enum { Open, Loading, Playing, Scoring, Finished } state = Open;
  string code;
  bool quick;
  std::map<int, Conn*> clients;
  std::map<int, Player> players;
  std::vector<Team> teams;
  u64 pack = 0, wins = 1;
  bool cpus = true;
  int host = 0;
  u64 round = 0;
  string cut_scene;
  Clock autostart = 0;
  std::set<int> ready;
  std::map<u64, u64> won;
  std::map<int, std::map<u64, u64>> scores;
  std::map<s64, std::vector<V>> commands, bonuses;
  std::vector<u32> recent;
  s64 last_bonus = -1, frame = -1;
  u64 start = 0, end = 0;
  Clock clock = 0;

  Lobby(string c, bool q) : code(std::move(c)), quick(q), pack(g_rules.packs.begin()->first) {
    for (u64 i = 0; i < 4; i++) teams.push_back({i, {}, 1});
  }
  void broadcast(const char* name, const std::vector<V>& f) {
    string p = packet(name, f);
    for (auto& [i, c] : clients) ws_send(c, p);
  }
  V settings() const { return A({U(pack), U(wins), B(cpus)}); }
  V team_list() const {
    std::vector<V> t;
    for (auto& x : teams) t.push_back(x.v());
    return A(t);
  }
  static V pairs(const std::map<u64, u64>& m) {
    std::vector<V> r;
    for (auto& [a, b] : m) r.push_back(A({U(a), U(b)}));
    return A(r);
  }
  int add(V custom, Conn* c, const string& player_name = "") {
    int i = 0;
    while (players.count(i)) i++;
    auto t = std::find_if(teams.begin(), teams.end(), [](Team& x) { return x.members.size() < x.size; });
    if (i > 3 || t == teams.end()) throw Bad{"lobby full"};
    string display = !c ? ("CPU " + std::to_string(i + 1))
                        : (!player_name.empty() ? ("T:" + player_name) : ("Player " + std::to_string(i + 1)));
    Player p{(u64)i, std::move(display), 1, i == host, std::move(custom), !c};
    broadcast("LobbyPlayerJoin", {p.v(), U(t->id)});
    players[i] = p;
    t->members.push_back((u64)i);
    if (c) {
      clients[i] = c;
      if (quick && clients.size() == 1) {
        pack = std::next(g_rules.packs.begin(), rng()() % g_rules.packs.size())->first;
        autostart = now() + 10000;
      }
      std::vector<V> all;
      for (auto& [j, q] : players) all.push_back(q.v());
      ws_send(c, packet("LobbyDetails", {S(code), settings(), A(all), team_list(), U(1), U(i)}));
    }
    rt_log("lobby: %s player %d joined%s", code.c_str(), i, c ? "" : " (CPU)");
    return i;
  }
  void remove(int i) {
    players.erase(i);
    for (auto& t : teams) std::erase(t.members, (u64)i);
    broadcast("LobbyPlayerLeave", {U(i)});
  }
  void leave(int i) {
    if (!clients.erase(i)) return;
    rt_log("lobby: %s player %d left", code.c_str(), i);
    if (clients.empty()) return;
    if (state == Open) remove(i);
    else if (players.count(i)) {
      players[i].status = 3;
      broadcast("LobbyPlayerUpdate", {players[i].v()});
    }
    if (i == host) {
      if (players.count(i)) players[i].host = false;
      host = clients.begin()->first;
      players[host].host = true;
      broadcast("LobbyHostChange", {U(host)});
    }
    advance();
  }
  void load() {
    state = Loading;
    ready.clear();
    if (cpus)
      while (players.size() < 4) add(A({}), nullptr);
    auto& l = g_rules.packs[pack];
    string scene = l[round++ % l.size()];
    if (clients.size() == 1 && !g_dedicated) {
      std::lock_guard<std::mutex> lock(g_level_mu);
      if (round == 1) cut_scene.swap(g_level);  // This lobby only. A later CPU game uses its own map pack.
      if (!cut_scene.empty()) scene = cut_scene;
    }
    rt_log("lobby: %s loading %s", code.c_str(), scene.c_str());
    broadcast("BattleLoad", {S(scene)});
  }
  void advance() {
    if (state == Loading && std::all_of(clients.begin(), clients.end(), [&](auto& c) { return ready.count(c.first); })) {
      state = Playing;
      scores.clear();
      commands.clear();
      bonuses.clear();
      recent.clear();
      last_bonus = -1;
      frame = -1;
      u64 stamp = epoch_ms();
      start = stamp + 3000;
      end = start + g_rules.seconds * 1000;
      clock = now() + 3000;
      broadcast("BattleStart", {U(stamp), U(start), U(end), U(kSteps)});
    }
    if (state == Scoring && std::all_of(clients.begin(), clients.end(), [&](auto& c) { return scores.count(c.first); })) {
      int ref = scores.count(host) ? host : scores.begin()->first;
      auto& s = scores[ref];
      for (auto& [i, o] : scores) {
        if (o != s) {
          rt_log("lobby: WARNING players disagree on the scores (DESYNC player %d [%s] vs host %d [%s])",
                 i, fmt_scores(o).c_str(), ref, fmt_scores(s).c_str());
        }
      }
      u64 best = 0, most = 0;
      for (auto& [t, n] : s) best = std::max(best, n);
      for (auto& [t, n] : s) most = std::max(most, won[t] += (n == best));
      bool done = most >= wins;
      broadcast("BattleResult", {pairs(s), pairs(won), B(done)});
      rt_log("lobby: %s round over%s", code.c_str(), done ? ", match finished" : "");
      if (!done) return load();
      state = quick ? Finished : Open;
      won.clear();
      std::vector<int> gone;
      for (auto& [i, p] : players)
        if (!clients.count(i)) gone.push_back(i);
      for (int i : gone) remove(i);
    }
  }
  s64 frames() const { return (s64)((end - start) * kFps / 1000); }
  Clock due() const {
    return state == Playing ? clock + (Clock)((frame + 1) * 1000 / kFps)
                            : (state == Open && autostart ? autostart : ~0ull);
  }
  void tick() {
    if (state == Open && autostart && now() >= autostart) {
      autostart = 0;
      load();
    }
    while (state == Playing && now() >= due()) {
      if (frame + 1 >= frames()) {
        state = Scoring;
        broadcast("BattleFinish", {});
        return;
      }
      frame++;
      std::vector<V> here;
      for (auto& [i, c] : clients) here.push_back(U(i));
      auto take = [&](auto& m) {
        auto it = m.find(frame);
        if (it == m.end()) return A({});
        V v = A(std::move(it->second));
        m.erase(it);
        return v;
      };
      V cmds = take(commands), bon = take(bonuses);
      broadcast("BattleServerUpdate", {U(frame), cmds, U(start + frame * 1000 / kFps), bon, A(here)});
    }
  }
  void activate(u64 team, const std::vector<V>& s, s64 target) {
    s64 f = frame + 1;
    // Every player reports the same pink mouse, so a report from before the last roulette is a repeat. A new one has to be answered
    // even while the last bonus still runs: the game ends that one early, and without an answer its wheel never stops.
    if (target <= last_bonus || s.empty() || team > 3) {
      rt_log("lobby: bonus refused (target=%lld last=%lld scores=%zu team=%llu)",
             (long long)target, (long long)last_bonus, s.size(), (unsigned long long)team);
      return;
    }
    u64 mine = 0;
    for (auto& x : s)
      if (x.a.size() >= 2 && x.a[0].n == team) mine = x.a[1].n;
    size_t rank = std::min<size_t>(
        3, std::count_if(s.begin(), s.end(), [&](auto& x) { return x.a.size() >= 2 && x.a[1].n > mine; }));
    double left = (double)(end - start) / 1000. - (double)f / kFps;
    std::vector<const Bonus*> pick;
    std::vector<double> w;
    for (auto& b : g_rules.bonuses)
      if (b.enabled && !std::count(recent.begin(), recent.end(), b.kind)) {
        auto* row = &b.odds[0];
        bool any = false;
        for (auto& o : b.odds)
          if (o.first >= left && (!any || o.first < row->first)) row = &o, any = true;
        pick.push_back(&b);
        w.push_back(row->second[rank]);
      }
    double sum = 0;
    for (double x : w) sum += x;
    if (!(sum > 0)) {
      rt_log("lobby: bonus refused (no odds)");
      return;
    }
    const Bonus& b = *pick[std::discrete_distribution<int>(w.begin(), w.end())(rng())];
    recent.push_back(b.kind);
    while (recent.size() > g_rules.memory) recent.erase(recent.begin());
    u64 spin = (u64)llround(60 * g_rules.spin);
    u64 effect = (u64)llround(60 * std::uniform_real_distribution<double>(b.low, std::max(b.low, b.high))(rng()));
    end += (u64)llround((spin + (b.pause ? effect : 0)) * 1000 / 60.);
    last_bonus = f;
    bonuses[f] = {A({U(team), U(b.kind), U(f), U(spin), U(effect), B(b.pause), U(end)})};
    rt_log("lobby: bonus %d (0x%08x) team %llu frame %lld spin %llu effect %llu",
           (int)b.kind, b.kind, (unsigned long long)team, (long long)f,
           (unsigned long long)spin, (unsigned long long)effect);
  }
  void receive(int i, const string& name, std::vector<V> f) {
    if (state == Open && i == host) {
      if (name == "LobbySettingsUpdate" && f[0].set && f[0].a.size() >= 3) {
        auto& s = f[0].a;
        if (g_rules.packs.count(s[0].n) && s[1].n >= 1 && s[1].n <= 3) {
          pack = s[0].n;
          wins = s[1].n;
          cpus = s[2].set;
          broadcast("LobbySettingsUpdate", {settings()});
        }
      } else if (name == "LobbyTeamUpdate") {
        std::vector<Team> t;
        std::vector<u64> all, here;
        u64 size = 0;
        bool ok = f[0].a.size() == 4;
        for (auto& x : f[0].a) {
          if (x.a.size() < 3) {
            ok = false;
            break;
          }
          Team n{x.a[0].n, {}, x.a[2].n};
          for (auto& m : x.a[1].a) n.members.push_back(m.n), all.push_back(m.n);
          ok = ok && n.id == t.size() && n.size <= 2 && n.members.size() <= n.size;
          size += n.size;
          t.push_back(n);
        }
        for (auto& [j, p] : players) here.push_back((u64)j);
        std::sort(all.begin(), all.end());
        if (ok && size == 4 && all == here) {
          teams = t;
          broadcast("LobbyTeamUpdate", {team_list()});
        }
      } else if (name == "LobbyStartGame") {
        if (cpus || clients.size() >= 2) load();
      } else if (name == "LobbyPlayerKick") {
        int j = (int)f[0].n;
        if (j != i && clients.count(j)) {
          Conn* c = clients[j];
          ws_send(c, "\x0f\xa1", 8);
          c->finish = true;
        }
      }
    } else if (name == "BattleReady" && state == Loading) {
      ready.insert(i);
      advance();
    } else if (name == "BattleClientUpdate" && state == Playing) {
      if (i == host) {
        for (auto& x : f[2].a) {
          if (x.a.size() >= 3) activate(x.a[0].n, x.a[1].a, (s64)std::min<u64>(x.a[2].n, INT32_MAX));
        }
      }
      for (auto& c : f[1].a) {
        auto& a = c.a;
        if (a.size() >= 6 && a[0].n == (u64)i && a[2].n == kPlaceArrow && a[1].n <= (u64)(frame + kFps) &&
            a[3].n < 65536 && a[4].n < 4 && a[5].n < kSteps) {
          s64 at = std::max(frame + 1, (s64)a[1].n);
          a[1] = U(at);
          auto& q = commands[at];
          if (q.size() < 64) {
            for (auto& v : a) v.set = true;
            q.push_back(c);
          }
        }
      }
    } else if (name == "BattleScores" && state == Scoring && !f[0].a.empty() && f[0].a.size() <= 4) {
      auto& m = scores[i];
      m.clear();
      for (auto& x : f[0].a)
        if (x.a.size() >= 2) m[x.a[0].n] = x.a[1].n;
      advance();
    }
  }
};

// ---------------------------------------------------------------- sockets
Sock g_gate = kBadSock, g_lan = kBadSock, g_udp = kBadSock, g_net_sock = kBadSock;
void shut(Sock& s) {
  if (s != kBadSock) sock_close(s);
  s = kBadSock;
}
sockaddr_in addr(u32 ip, int port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(ip);
  a.sin_port = htons((u16)port);
  return a;
}
u32 any_ip() { return loopback_only() ? INADDR_LOOPBACK : INADDR_ANY; }

Sock listen_on(u32 ip, int port, bool exclusive = true) {
  Sock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == kBadSock) return s;
  sock_nosigpipe(s);
#ifdef _WIN32
  int y = 1;
  setsockopt(s, SOL_SOCKET, exclusive ? SO_EXCLUSIVEADDRUSE : SO_REUSEADDR, (const char*)&y, sizeof y);
#else
  (void)exclusive;
  int y = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&y, sizeof y);
#endif
  sockaddr_in a = addr(ip, port);
  if (bind(s, (sockaddr*)&a, sizeof a) || listen(s, 32)) {
    shut(s);
    return s;
  }
  sock_nonblock(s);
  return s;
}

int port_of(Sock s) {
  sockaddr_in a{};
  SockLen n = sizeof a;
  getsockname(s, (sockaddr*)&a, &n);
  return ntohs(a.sin_port);
}

bool private_ip(u32 ip) {
  return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8 || (ip >> 16) == 0xa9fe ||
         (ip >> 24) == 127;
}
bool shared_ip(u32 ip) { return private_ip(ip) || (ip >> 22) == ((100u << 2) | 1) || !ip; }

std::vector<u32> own_ips() {
  if (loopback_only()) return {INADDR_LOOPBACK};
  std::vector<u32> v;
#ifdef _WIN32
  char h[256] = "";
  gethostname(h, sizeof h);
  addrinfo hint{}, *r = nullptr;
  hint.ai_family = AF_INET;
  if (!getaddrinfo(h, nullptr, &hint, &r)) {
    for (auto* p = r; p; p = p->ai_next) v.push_back(ntohl(((sockaddr_in*)p->ai_addr)->sin_addr.s_addr));
    freeaddrinfo(r);
  }
#else
  ifaddrs* ifs = nullptr;
  if (getifaddrs(&ifs) == 0) {
    for (auto* p = ifs; p; p = p->ifa_next) {
      if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
      if (!(p->ifa_flags & IFF_UP) || (p->ifa_flags & IFF_LOOPBACK)) continue;
      v.push_back(ntohl(((sockaddr_in*)p->ifa_addr)->sin_addr.s_addr));
    }
    freeifaddrs(ifs);
  }
#endif
  return v;
}

void host_lan() {
  if (!g_dedicated && g_lan == kBadSock) {
    // When loopback gatekeeper already holds TCP 27890 (Android/macOS/iOS), bind LAN TCP on an ephemeral port;
    // UDP 27890 still answers discovery with the actual TCP port.
    g_lan = (g_port == kLanPort) ? listen_on(any_ip(), 0) : listen_on(any_ip(), kLanPort);
    if (g_lan == kBadSock) g_lan = listen_on(any_ip(), 0);
  }
  if (g_udp == kBadSock && (!g_dedicated || (g_cfg.lan_broadcast && !g_cfg.local_only))) {
    g_udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_udp != kBadSock) {
      sock_nosigpipe(g_udp);
      int y = 1;
      setsockopt(g_udp, SOL_SOCKET, SO_REUSEADDR, (const char*)&y, sizeof y);
      sockaddr_in a = addr(any_ip(), kLanPort);
      if (bind(g_udp, (sockaddr*)&a, sizeof a)) shut(g_udp);
      else sock_nonblock(g_udp);
    }
  }
  if ((!g_dedicated && g_lan == kBadSock) || (!g_dedicated && g_udp == kBadSock)) {
    rt_log("multiplayer: cannot open the local network ports, error %d", sock_err());
  }
}

// ---------------------------------------------------------------- router port mapping (UPnP + NAT-PMP fallback + STUN)
struct Shared {
  std::mutex mu;
  std::condition_variable cv;
  bool want = false;
  bool quit = false;
  MpOnline state = MpOnline::Off;
  u32 ip = 0;
  int port = 0;
  int target_port = kMpOnlinePort;
  string key;
  string save_dir;
  string dedicated_server;
  string player_name;
  std::map<string, Remote> invites;
} g_sh;

string normalize_server_addr(const string& raw, bool* valid_out) {
  if (valid_out) *valid_out = true;
  string s = raw;
  while (!s.empty() && (unsigned char)s.front() <= ' ') s.erase(s.begin());
  while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
  if (s.empty()) return "";
  auto starts_ci = [&](const char* pfx) {
    size_t n = strlen(pfx);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
      if (tolower((unsigned char)s[i]) != tolower((unsigned char)pfx[i])) return false;
    }
    return true;
  };
  if (starts_ci("http://")) s.erase(0, 7);
  else if (starts_ci("https://")) s.erase(0, 8);
  size_t slash = s.find('/');
  if (slash != string::npos) s.erase(slash);
  while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
  if (s.empty() || s.size() > 200) {
    if (valid_out) *valid_out = false;
    return "";
  }
  for (unsigned char ch : s) {
    if (ch <= ' ' || ch >= 0x7f || ch == '"' || ch == '\\') {
      if (valid_out) *valid_out = false;
      return "";
    }
  }
  bool has_port = false;
  if (s.front() == '[') {
    size_t rb = s.find(']');
    if (rb == string::npos) {
      if (valid_out) *valid_out = false;
      return "";
    }
    has_port = (rb + 1 < s.size() && s[rb + 1] == ':');
  } else {
    size_t col = s.rfind(':');
    if (col != string::npos && s.find(':') == col) {
      has_port = true;
    }
  }
  if (!has_port && s.front() != '[') s += ":27890";
  return s;
}

void wake_online() { g_sh.cv.notify_all(); }

string between(const string& s, const string& a, const string& b, size_t from = 0) {
  size_t i = s.find(a, from);
  if (i == string::npos) return "";
  i += a.size();
  size_t j = s.find(b, i);
  return j == string::npos ? "" : s.substr(i, j - i);
}

struct Router {
  sockaddr_in at{};
  string host, control, service;
  u32 self = 0;
};

string http_req(const sockaddr_in& to, const string& req, u32* self = nullptr) {
  Sock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == kBadSock) return "";
  sock_nosigpipe(s);
  sock_nonblock(s);
  connect(s, (const sockaddr*)&to, sizeof to);
  string r;
  PollFd p{s, kPollOut, 0};
  if (sock_poll(&p, 1, 3000) == 1 && !(p.revents & (POLLERR | POLLHUP))) {
    int err = 0;
    SockLen elen = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &elen);
    if (!err) {
      if (self) {
        sockaddr_in a{};
        SockLen n = sizeof a;
        getsockname(s, (sockaddr*)&a, &n);
        *self = ntohl(a.sin_addr.s_addr);
      }
      send(s, req.data(), (int)req.size(), kSendFlags);
      char b[4096];
      Clock stop = now() + 4000;
      while (now() < stop && r.size() < (1 << 18)) {
        p = {s, kPollIn, 0};
        if (sock_poll(&p, 1, 1000) < 1) continue;
        int n = (int)recv(s, b, sizeof b, 0);
        if (n <= 0) break;
        r.append(b, n);
        size_t h = r.find("\r\n\r\n");
        if (h != string::npos) {
          string low = r.substr(0, h);
          for (auto& c : low) c = (char)tolower((unsigned char)c);
          size_t l = low.find("content-length:");
          if (l != string::npos && r.size() >= h + 4 + strtoull(low.c_str() + l + 15, nullptr, 10)) break;
        }
      }
    }
  }
  sock_close(s);
  return r;
}

bool find_router(Router& out) {
  std::vector<Sock> socks;
  sockaddr_in to = addr(0xeffffffa, 1900);
  if (const char* t = test_env("CCR_SSDP")) to = addr(INADDR_LOOPBACK, atoi(t));
  else if (loopback_only()) return false;
  for (u32 ip : own_ips()) {
    Sock s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kBadSock) continue;
    sock_nosigpipe(s);
    sockaddr_in a = addr(ip, 0);
    if (bind(s, (sockaddr*)&a, sizeof a)) {
      sock_close(s);
      continue;
    }
    sock_nonblock(s);
    socks.push_back(s);
  }
  bool ok = false;
  std::set<string> tried;
  for (int round = 0; round < 2 && !ok; round++) {
    for (Sock s : socks)
      for (const char* st : {"urn:schemas-upnp-org:service:WANIPConnection:1",
                             "urn:schemas-upnp-org:device:InternetGatewayDevice:1",
                             "urn:schemas-upnp-org:device:InternetGatewayDevice:2"}) {
        string m = string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ") +
                   st + "\r\n\r\n";
        sendto(s, m.data(), (int)m.size(), 0, (sockaddr*)&to, sizeof to);
      }
    for (Clock stop = now() + 1800; now() < stop && !ok;) {
      std::vector<PollFd> p;
      for (Sock s : socks) p.push_back({s, kPollIn, 0});
      if (p.empty()) break;
      if (sock_poll(p.data(), p.size(), 300) < 1) continue;
      for (auto& f : p)
        if (f.revents & kPollIn) {
          char b[2048];
          sockaddr_in from{};
          SockLen fl = sizeof from;
          int n = (int)recvfrom(f.fd, b, sizeof b, 0, (sockaddr*)&from, &fl);
          if (n <= 0) continue;
          string r(b, n), low = r;
          for (auto& c : low) c = (char)tolower((unsigned char)c);
          size_t l = low.find("location:");
          if (l == string::npos) continue;
          size_t cr = r.find('\r', l);
          if (cr == string::npos) continue;
          string url = r.substr(l + 9, cr - l - 9);
          size_t fnb = url.find_first_not_of(' ');
          if (fnb != string::npos) url.erase(0, fnb);
          if (!tried.insert(url).second || url.rfind("http://", 0)) continue;
          Router g;
          size_t sl = url.find('/', 7);
          g.host = url.substr(7, sl == string::npos ? sl : sl - 7);
          string path = sl == string::npos ? "/" : url.substr(sl);
          size_t co = g.host.find(':');
          in_addr ip{};
          if (inet_pton(AF_INET, g.host.substr(0, co).c_str(), &ip) != 1 || ip.s_addr != from.sin_addr.s_addr) continue;
          g.at = addr(ntohl(ip.s_addr), co == string::npos ? 80 : atoi(g.host.c_str() + co + 1));
          string d = http_req(g.at, "GET " + path + " HTTP/1.1\r\nHost: " + g.host + "\r\nConnection: close\r\n\r\n", &g.self);
          for (const char* t : {"urn:schemas-upnp-org:service:WANIPConnection:",
                                "urn:schemas-upnp-org:service:WANPPPConnection:"})
            if (size_t i = d.find(t); !ok && i != string::npos) {
              g.service = d.substr(i, strlen(t) + 1);
              g.control = between(d, "<controlURL>", "</controlURL>", i);
              if (g.control.rfind("http://", 0) == 0) {
                size_t q = g.control.find('/', 7);
                g.control = q == string::npos ? "/" : g.control.substr(q);
              }
              if (g.control.empty() || g.control.find_first_of("\r\n ") != string::npos) continue;
              if (g.control[0] != '/') g.control = "/" + g.control;
              out = g;
              ok = true;
            }
        }
    }
  }
  for (Sock s : socks) sock_close(s);
  return ok;
}

string soap(const Router& g, const string& action, const string& args) {
  string body =
      "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
      action + " xmlns:u=\"" + g.service + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>";
  return http_req(g.at,
                  "POST " + g.control + " HTTP/1.1\r\nHost: " + g.host +
                      "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + g.service + "#" + action +
                      "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
}

bool worked(const string& r) { return r.compare(0, 5, "HTTP/") == 0 && r.size() > 12 && r.compare(9, 3, "200") == 0; }

bool map_port(const Router& g, int ext_port, int int_port, bool& lasting) {
  in_addr me{};
  me.s_addr = htonl(g.self);
  char ip[32];
  inet_ntop(AF_INET, &me, ip, sizeof ip);
  auto ask = [&](int lease) {
    return soap(g, "AddPortMapping",
                "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(ext_port) +
                    "</NewExternalPort><NewProtocol>TCP</NewProtocol><NewInternalPort>" + std::to_string(int_port) +
                    "</NewInternalPort><NewInternalClient>" + ip +
                    "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>ChuChu Rocket "
                    "Universe</NewPortMappingDescription><NewLeaseDuration>" +
                    std::to_string(lease) + "</NewLeaseDuration>");
  };
  string r = ask(3600);
  lasting = false;
  if (!worked(r) && r.find("<errorCode>725<") != string::npos) lasting = true, r = ask(0);
  if (!worked(r))
    rt_log("multiplayer: the router refused the port, error %s", between(r, "<errorCode>", "</errorCode>").c_str());
  return worked(r);
}

void unmap_port(const Router& g, int ext_port) {
  soap(g, "DeletePortMapping",
       "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(ext_port) +
           "</NewExternalPort><NewProtocol>TCP</NewProtocol>");
}

// RFC 6886 NAT-PMP TCP mapping (opcode 0 external address, opcode 2 TCP mapping). lifetime=0 removes the mapping.
bool natpmp_map_tcp(u32 gw_ip, uint16_t internal_port, uint16_t external_port, uint32_t lifetime,
                    u32& out_ext_ip, uint16_t& out_ext_port) {
  Sock s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s == kBadSock) return false;
  sock_nosigpipe(s);
  sock_nonblock(s);
  sockaddr_in gw = addr(gw_ip, 5351);
  u8 ask_ip[2] = {0, 0};
  u8 ask_map[12] = {
      0, 2, 0, 0,
      (u8)(internal_port >> 8), (u8)internal_port,
      (u8)(external_port >> 8), (u8)external_port,
      (u8)(lifetime >> 24), (u8)(lifetime >> 16), (u8)(lifetime >> 8), (u8)lifetime};
  bool got_ip = (lifetime == 0);
  bool got_map = false;
  out_ext_ip = 0;
  out_ext_port = 0;
  for (int attempt = 0; attempt < 3 && !(got_ip && got_map); ++attempt) {
    if (!got_ip) sendto(s, (const char*)ask_ip, sizeof ask_ip, 0, (sockaddr*)&gw, sizeof gw);
    if (!got_map) sendto(s, (const char*)ask_map, sizeof ask_map, 0, (sockaddr*)&gw, sizeof gw);
    Clock stop = now() + (Clock)(250 << attempt);
    while (now() < stop && !(got_ip && got_map)) {
      PollFd p{s, kPollIn, 0};
      if (sock_poll(&p, 1, 50) < 1) continue;
      u8 b[64];
      sockaddr_in from{};
      SockLen fl = sizeof from;
      int n = (int)recvfrom(s, (char*)b, sizeof b, 0, (sockaddr*)&from, &fl);
      if (n < 4 || from.sin_addr.s_addr != gw.sin_addr.s_addr || b[0] != 0 || b[2] != 0 || b[3] != 0) continue;
      if (b[1] == 128 && n >= 12) {
        out_ext_ip = (u32)b[8] << 24 | (u32)b[9] << 16 | (u32)b[10] << 8 | (u32)b[11];
        got_ip = true;
      } else if (b[1] == 130 && n >= 16) {
        uint16_t ip = (uint16_t)((u16)b[8] << 8 | b[9]);
        if (ip == internal_port) {
          out_ext_port = (uint16_t)((u16)b[10] << 8 | b[11]);
          got_map = (lifetime == 0) || (out_ext_port != 0);
        }
      }
    }
  }
  sock_close(s);
  return got_ip && got_map;
}

bool try_natpmp(int target_port, u32& out_gw, u32& out_ip, int& out_ext_port) {
  if (loopback_only()) return false;
  std::set<u32> cands;
  for (u32 self : own_ips()) {
    if (!private_ip(self)) continue;
    cands.insert((self & 0xFFFFFF00u) | 1u);
    cands.insert((self & 0xFFFFFF00u) | 254u);
  }
  for (u32 gw : cands) {
    u32 ext_ip = 0;
    uint16_t ext_port = 0;
    if (natpmp_map_tcp(gw, (uint16_t)target_port, (uint16_t)target_port, 3600, ext_ip, ext_port)) {
      out_gw = gw;
      out_ip = ext_ip;
      out_ext_port = ext_port;
      return true;
    }
  }
  return false;
}

u32 stun_ip() {
  if (loopback_only()) return 0;
  addrinfo hint{}, *r = nullptr;
  hint.ai_family = AF_INET;
  if (getaddrinfo("stun.cloudflare.com", "3478", &hint, &r)) return 0;
  string id = random_bytes(12), q = string("\0\1\0\0\x21\x12\xa4\x42", 8) + id;
  u32 ip = 0;
  Sock s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s != kBadSock) {
    sock_nosigpipe(s);
    if (!connect(s, r->ai_addr, (SockLen)r->ai_addrlen)) {
      for (int i = 0; i < 3 && !ip; i++) {
        send(s, q.data(), (int)q.size(), kSendFlags);
        PollFd p{s, kPollIn, 0};
        if (sock_poll(&p, 1, 1000) < 1) continue;
        u8 b[512];
        int n = (int)recv(s, (char*)b, sizeof b, 0);
        if (n < 20 || b[0] != 1 || b[1] != 1 || memcmp(b + 8, id.data(), 12)) continue;
        for (int o = 20; o + 4 <= n;) {
          int t = b[o] << 8 | b[o + 1], l = b[o + 2] << 8 | b[o + 3];
          if (t == 0x20 && l >= 8 && o + 12 <= n && b[o + 5] == 1)
            ip = ((u32)b[o + 8] << 24 | (u32)b[o + 9] << 16 | (u32)b[o + 10] << 8 | (u32)b[o + 11]) ^ 0x2112a442u;
          o += 4 + ((l + 3) & ~3);
        }
      }
    }
    sock_close(s);
  }
  freeaddrinfo(r);
  return ip;
}

void online_thread_fn() {
  Router g;
  int port = 0, target = kMpOnlinePort;
  u32 natpmp_gw = 0;
  bool mapped_upnp = false, mapped_natpmp = false, lasting = false;
  Clock renew = 0;
  for (;;) {
    bool want = false, quit = false;
    {
      std::unique_lock<std::mutex> l(g_sh.mu);
      if (mapped_upnp || mapped_natpmp) {
        g_sh.cv.wait_for(l, std::chrono::seconds(60), [] { return !g_sh.want || g_sh.quit; });
      } else {
        g_sh.cv.wait(l, [] { return (g_sh.want && g_sh.state == MpOnline::Opening) || g_sh.quit; });
      }
      want = g_sh.want;
      quit = g_sh.quit;
      target = g_sh.target_port;
    }
    auto report = [](MpOnline s, u32 ip = 0, int p = 0) {
      std::lock_guard<std::mutex> l(g_sh.mu);
      if (!g_sh.want) return;
      g_sh.state = s;
      g_sh.ip = ip;
      g_sh.port = p;
      rt_log("multiplayer: online state %d", (int)s);
    };
    if (!want || quit) {
      if (mapped_upnp) unmap_port(g, port);
      if (mapped_natpmp) {
        u32 tmp_ip = 0;
        uint16_t tmp_p = 0;
        natpmp_map_tcp(natpmp_gw, (uint16_t)target, (uint16_t)port, 0, tmp_ip, tmp_p);
      }
      mapped_upnp = mapped_natpmp = false;
      if (quit) return;
      continue;
    }
    if (mapped_upnp) {
      if (!lasting && now() > renew) {
        bool x = false;
        renew = now() + 1800000;
        if (!map_port(g, port, target, x)) rt_log("multiplayer: could not renew the UPnP port");
      }
      continue;
    }
    if (mapped_natpmp) {
      if (now() > renew) {
        u32 tmp_ip = 0;
        uint16_t tmp_p = 0;
        renew = now() + 1800000;
        if (!natpmp_map_tcp(natpmp_gw, (uint16_t)target, (uint16_t)port, 3600, tmp_ip, tmp_p))
          rt_log("multiplayer: could not renew the NAT-PMP port");
      }
      continue;
    }
    {
      std::lock_guard<std::mutex> l(g_sh.mu);
      if (g_sh.state != MpOnline::Opening) continue;
    }
    if (find_router(g)) {
      string e = soap(g, "GetExternalIPAddress", "");
      in_addr a{};
      inet_pton(AF_INET, between(e, "<NewExternalIPAddress>", "</NewExternalIPAddress>").c_str(), &a);
      u32 ip = ntohl(a.s_addr);
      if (shared_ip(ip) && !((ip >> 24) == 127 && loopback_only())) {
        rt_log("multiplayer: the router has no public address of its own");
        report(MpOnline::Blocked);
        continue;
      }
      port = target;
      for (int i = 0; i < 3 && !mapped_upnp; i++) {
        if (i) port = 28000 + (int)((u8)random_bytes(1)[0]) * 4 + i;
        mapped_upnp = map_port(g, port, target, lasting);
      }
      renew = now() + 1800000;
      report(mapped_upnp ? MpOnline::Ready : MpOnline::Manual, ip, mapped_upnp ? port : target);
      continue;
    }
    // UPnP unavailable: try NAT-PMP before STUN fallback
    u32 npmp_ip = 0;
    if (try_natpmp(target, natpmp_gw, npmp_ip, port)) {
      if (shared_ip(npmp_ip)) {
        u32 tmp_ip = 0;
        uint16_t tmp_p = 0;
        natpmp_map_tcp(natpmp_gw, (uint16_t)target, (uint16_t)port, 0, tmp_ip, tmp_p);
        rt_log("multiplayer: NAT-PMP router is behind CGNAT/private IP");
        report(MpOnline::Blocked);
        continue;
      }
      mapped_natpmp = true;
      renew = now() + 1800000;
      rt_log("multiplayer: opened TCP port %d via NAT-PMP", port);
      report(MpOnline::Ready, npmp_ip, port);
      continue;
    }
    rt_log("multiplayer: no UPnP/NAT-PMP router answered");
    u32 ip = stun_ip();
    report(ip ? MpOnline::Manual : MpOnline::Failed, ip, target);
  }
}

// ---------------------------------------------------------------- requests
struct Search {
  Conn* who;
  string code, body, id, player_name;
  bool quick;
  Clock next, until;
  Sock s;
  bool online = false;
  Remote remote;
  bool incompatible = false;
};
std::list<Search> g_search;
std::map<string, Remote> g_tunnels;

enum class No { Code, Full, Now, Version };
constexpr char kVersionError[] = "Incompatible game rules";
string refuse(No why) {
  static const struct {
    int number, text;
    const char* log;
  } t[] = {{983172068, 164390303, "Invalid lobby code"},
           {-2024000871, 1561264431, "Lobby full"},
           {1930544219, 56371560, "Lobby unavailable"},
           {1930544219, 56371560, kVersionError}};
  auto& e = t[(int)why];
  return encode("LobbyResult", {A({U((u64)(s64)e.number), U(1), S(e.log), V{}, U((u64)(s64)e.text)})});
}

void reply(Conn* c, const string& body, const char* mime = "application/octet-stream") {
  c->out += "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\nContent-Type: " + mime + "\r\nConnection: close\r\n\r\n" + body;
  c->finish = true;
  c->until = now() + 5000;
}

string make_ticket(const std::shared_ptr<Lobby>& r, const string& player_name = "") {
  string t = hex(random_bytes(12));
  g_tickets[t] = {r, now() + 60000, player_name};
  return t;
}

string admit(const std::shared_ptr<Lobby>& r, bool quick, Conn* c, const string& player_name = "") {
  string t = make_ticket(r, player_name);
  string url = "ws://" + url_base_for(c) + "/battle";
  return quick ? encode("MatchResult", {V{}, S(t), S(r->code), S(r->code), S(url), S(t)})
               : encode("LobbyResult", {V{}, S(url), S(t), S(r->code)});
}

std::shared_ptr<Lobby> make_room(bool quick) {
  if (g_dedicated && g_rooms.size() >= g_cfg.max_rooms) return nullptr;
  string c;
  do {
    c.clear();
    for (int i = 0; i < 4; i++) c += "ABCDEFGHJKLMNPQRSTUVWXYZ"[rng()() % 24];
  } while (g_rooms.count(c) || profanity_contains(c));
  host_lan();
  return g_rooms[c] = std::make_shared<Lobby>(c, quick);
}

bool joinable(const std::shared_ptr<Lobby>& r) { return r->state == Lobby::Open && r->clients.size() < 4; }
std::shared_ptr<Lobby> quick_room() {
  for (auto& [c, r] : g_rooms)
    if (r->quick && joinable(r)) return r;
  return nullptr;
}

Conn* dial(const Remote& to, K after, const string& req) {
  auto n = std::make_unique<Conn>();
  n->s = socket(AF_INET, SOCK_STREAM, 0);
  if (n->s == kBadSock) return nullptr;
  sock_nosigpipe(n->s);
  sock_nonblock(n->s);
  sock_nodelay(n->s);
  n->k = K::Dial;
  n->to = to;
  n->ready = false;
  n->held = req;
  n->stream = (after == K::Pipe);
  n->until = now() + 6000;
  if (connect(n->s, (const sockaddr*)&to.to, sizeof to.to) && !sock_inprogress()) {
    sock_close(n->s);
    return nullptr;
  }
  g_conns.push_back(std::move(n));
  return g_conns.back().get();
}

void fetch(Conn* c, const Remote& to, const string& kind, const string& body, const string& player_name = "") {
  string hdrs = "POST " + kind + " HTTP/1.1\r\nHost: ccr\r\nX-CCR: " + g_rules.tag;
  if (!player_name.empty()) hdrs += "\r\nX-CCR-Name: " + player_name;
  hdrs += "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  Conn* u = dial(to, K::Fetch, hdrs);
  if (!u) return reply(c, refuse(No::Now));
  u->peer = c;
  c->peer = u;
  u->kind = kind;
}

void start_search(Conn* c, const string& code, bool quick, const string& body, const string& player_name = "") {
  c->k = K::Wait;
  c->until = now() + 20000;
  Search q{c, code, body, random_bytes(8), player_name, quick, 0, now() + (quick ? 900 : 1600), kBadSock};
  if (!quick) {
    std::lock_guard<std::mutex> l(g_sh.mu);
    auto it = g_sh.invites.find(code);
    if (it != g_sh.invites.end()) q.online = true, q.remote = it->second, q.until = now() + 700;
  }
  if (test_env("CCR_NO_LAN")) q.until = 0;
  q.s = socket(AF_INET, SOCK_DGRAM, 0);
  if (q.s != kBadSock) {
    sock_nosigpipe(q.s);
    int y = 1;
    setsockopt(q.s, SOL_SOCKET, SO_BROADCAST, (const char*)&y, sizeof y);
    sockaddr_in a = addr(any_ip(), 0);
    bind(q.s, (sockaddr*)&a, sizeof a);
    sock_nonblock(q.s);
  }
  g_search.push_back(std::move(q));
}

bool resolve_server_remote(const string& hostport, Remote& out) {
  size_t col = hostport.rfind(':');
  if (col == string::npos || col == 0 || col + 1 >= hostport.size()) return false;
  string host = hostport.substr(0, col);
  string port_str = hostport.substr(col + 1);
  if (host.size() >= 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) return false;
  out.to = *(const sockaddr_in*)res->ai_addr;
  out.key.clear();
  freeaddrinfo(res);
  return true;
}

void handle_request(Conn* c, const string& path, const string& body, const string& tag, const string& player_name = "") {
  if (c->local || g_dedicated) {
    if (g_dedicated && !tag.empty() && tag != g_rules.tag) {
      rt_log("multiplayer: dedicated refused a different version");
      return reply(c, refuse(No::Version));
    }
    if (path == "/") {
      return reply(c, "{\"code\":0,\"server\":\"http://" + url_base_for(c) + "/\"}", "application/json");
    }
    if (path == "/clientAuth/login") {
      string tok = hex(random_bytes(8));
      string nm = parse_login_name(body);
      if (!nm.empty()) {
        if (g_sessions.size() > 512) g_sessions.clear();
        g_sessions[tok] = {nm, now() + 3600000};
      }
      return reply(c, encode("LoginResult", {V{}, S(tok)}));
    }
    if (path == "/matchmaking/cancel") return reply(c, "\x7f");
    if (c->local && !g_dedicated && (path == "/gameLobby/create" || path == "/gameLobby/join" || path == "/matchmaking/match")) {
      string srv = mp_get_server();
      if (!srv.empty()) {
        Remote to;
        if (!resolve_server_remote(srv, to)) {
          rt_log("multiplayer: cannot resolve dedicated server %s", srv.c_str());
          return reply(c, refuse(No::Now));
        }
        c->k = K::Wait;
        c->until = now() + 10000;
        fetch(c, to, path, body, player_name);
        return;
      }
    }
    if (path == "/gameLobby/create") {
      auto r = make_room(false);
      return reply(c, r ? admit(r, false, c, player_name) : refuse(No::Now));
    }
    if (path == "/matchmaking/match") {
      if (auto r = quick_room()) return reply(c, admit(r, true, c, player_name));
      if (g_dedicated) {
        auto r = make_room(true);
        return reply(c, r ? admit(r, true, c, player_name) : refuse(No::Now));
      }
      return start_search(c, "", true, body, player_name);
    }
  } else if (tag != g_rules.tag) {
    rt_log("multiplayer: refused a different version");
    return reply(c, refuse(No::Version));
  }
  if (path == "/matchmaking/match" && !c->internet) {
    auto r = quick_room();
    return reply(c, r ? admit(r, true, c, player_name) : encode("MatchResult", {A({U(1), U(1), S("No game")})}));
  }
  if (path != "/gameLobby/join") throw Bad{"unknown request"};
  auto jr = Reader{body}.message("JoinRequest");
  string code = jr.size() >= 2 ? jr[1].s : "";
  auto it = g_rooms.find(code);
  if (it != g_rooms.end())
    return reply(c, joinable(it->second) ? admit(it->second, false, c, player_name)
                                         : refuse(it->second->clients.size() >= 4 ? No::Full : No::Now));
  if (g_dedicated || !c->local || code.size() != 4 ||
      code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != string::npos)
    return reply(c, refuse(No::Code));
  start_search(c, code, false, body, player_name);
}

void fetched(Conn* u) {
  size_t h = u->in.find("\r\n\r\n");
  Conn* c = u->peer;
  string out = refuse(No::Now);
  bool quick = (u->kind == "/matchmaking/match");
  try {
    if (h == string::npos) throw Bad{"no answer"};
    auto f = Reader{std::string_view(u->in).substr(h + 4)}.message(quick ? "MatchResult" : "LobbyResult");
    if (f[0].a.size() > 2 && f[0].a[2].s == kVersionError) g_incompatible = true;
    int url = quick ? 4 : 1;
    if (!f[0].set && f[url].set) {
      string id = "/remote/" + hex(random_bytes(8));
      if (g_tunnels.size() > 32) g_tunnels.clear();
      g_tunnels[id] = u->to;
      f[url] = S("ws://127.0.0.1:" + std::to_string(g_port) + id);
      if (!mp_get_server().empty() && u->to.key.empty()) {
        rt_log("multiplayer: routing via dedicated server %s", mp_get_server().c_str());
      } else {
        rt_log("multiplayer: joining %s", u->to.key.empty() ? "on the local network" : "over the internet");
      }
    }
    out = encode(quick ? "MatchResult" : "LobbyResult", f);
  } catch (const Bad& e) {
    rt_log("multiplayer: the other PC sent a bad answer: %s", e.why);
  }
  u->peer = nullptr;
  u->dead = true;
  if (c) {
    c->peer = nullptr;
    reply(c, out);
  }
}

void websocket(Conn* c, const string& key) {
  c->k = K::Ws;
  c->until = now() + 20000;
  c->out += "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Protocol: "
            "chat\r\nSec-WebSocket-Accept: " +
            base64(sha1_raw(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")) + "\r\n\r\n";
}

bool parse_http(Conn* c) {
  size_t e = c->in.find("\r\n\r\n");
  if (e == string::npos) {
    if (c->in.size() > 8192) throw Bad{"oversized request"};
    return false;
  }
  std::map<string, string> h;
  string head = c->in.substr(0, e);
  string line = head.substr(0, head.find("\r\n"));
  for (size_t p = head.find("\r\n"); p != string::npos;) {
    size_t n = head.find("\r\n", p + 2);
    string l = head.substr(p + 2, n == string::npos ? n : n - p - 2);
    size_t q = l.find(':');
    if (q != string::npos) {
      string k = l.substr(0, q);
      for (auto& x : k) x = (char)tolower((unsigned char)x);
      q = l.find_first_not_of(' ', q + 1);
      h[k] = q == string::npos ? "" : l.substr(q);
    }
    p = n;
  }
  if (h.count("host")) c->req_host = sanitize_host(h["host"]);
  size_t a = line.find(' '), b = line.find(' ', a + 1);
  if (b == string::npos) throw Bad{"bad request"};
  string method = line.substr(0, a), path = line.substr(a + 1, b - a - 1);
  if (method == "GET" && path == "/battle") {
    c->in.erase(0, e + 4);
    websocket(c, h["sec-websocket-key"]);
    return true;
  }
  if (method == "GET" && path == "/" && (c->local || g_dedicated)) {
    c->in.erase(0, e + 4);
    handle_request(c, path, "", h["x-ccr"]);
    return false;
  }
  if (method == "GET" && c->local && !g_dedicated && g_tunnels.count(path)) {
    string req = "GET /battle" + c->in.substr(b);
    Conn* u = dial(g_tunnels[path], K::Pipe, req);
    if (!u) throw Bad{"no connection"};
    c->in.clear();
    c->k = K::Pipe;
    c->peer = u;
    u->peer = c;
    c->until = u->until = now() + 60000;
    u->until = now() + 6000;
    return false;
  }
  if (method != "POST") throw Bad{"bad request"};
  size_t n = strtoul(h["content-length"].c_str(), nullptr, 10);
  if (n > 4096) throw Bad{"oversized request"};
  if (c->in.size() < e + 4 + n) return false;
  string body = c->in.substr(e + 4, n);
  c->in.erase(0, e + 4 + n);
  string pname = sanitize_player_name(h["x-ccr-name"]);
  if (c->local && !g_dedicated) {
    string custom = mp_get_player_name();
    if (!custom.empty()) pname = custom;
  }
  if (pname.empty() && h.count("authorization")) {
    string auth = h["authorization"];
    if (auth.size() > 7 && (auth.rfind("Bearer ", 0) == 0 || auth.rfind("bearer ", 0) == 0)) auth.erase(0, 7);
    auto sit = g_sessions.find(auth);
    if (sit != g_sessions.end()) pname = sit->second.name;
  }
  handle_request(c, path, body, h["x-ccr"], pname);
  return false;
}

bool parse_ws(Conn* c) {
  auto& b = c->in;
  if (b.size() < 2) return false;
  u8 op = (u8)b[0], l = (u8)b[1];
  if ((op != 130 && op != 136 && op != 137 && op != 138) || !(l & 128)) throw Bad{"unexpected frame"};
  size_t n = l & 127, p = 2;
  if (n == 127) throw Bad{"oversized frame"};
  if (n == 126) {
    if (b.size() < 4) return false;
    n = (size_t)(u8)b[2] << 8 | (u8)b[3];
    p = 4;
  }
  if (n > 16384) throw Bad{"oversized frame"};
  if (b.size() < p + 4 + n) return false;
  string d = b.substr(p + 4, n);
  for (size_t i = 0; i < n; i++) d[i] ^= b[p + (i % 4)];
  b.erase(0, p + 4 + n);
  c->until = now() + 20000;
  if (op == 136) {
    ws_send(c, d.substr(0, 125), 8);
    c->finish = true;
    return false;
  }
  if (op == 137) ws_send(c, d.substr(0, 125), 10);
  if (op != 130) return true;
  Reader r{d};
  int id = (int)(u32)r.number();
  string name;
  for (auto& [k, v] : ids())
    if (v == id) name = k;
  if (name.empty()) throw Bad{"unknown message"};
  auto f = r.message(name);
  if (c->room) {
    auto room = c->room;
    room->receive(c->index, name, std::move(f));
    return true;
  }
  if (name != "LobbyJoin" || f.size() < 4 || !f[0].set || !f[2].set) throw Bad{"expected LobbyJoin"};
  auto it = g_tickets.find(f[0].s);
  if (it == g_tickets.end()) throw Bad{"unknown ticket"};
  auto room = it->second.room;
  string pname = it->second.name;
  g_tickets.erase(it);
  if (room->code != f[2].s || !joinable(room)) throw Bad{"lobby closed"};
  if (f[3].a.size() > 8) throw Bad{"oversized player"};
  for (auto& x : f[3].a)
    if (x.s.size() > 64) throw Bad{"oversized player"};
  f[3].set = true;
  c->index = room->add(f[3], c, pname);
  c->room = room;
  return true;
}

void process_data(Conn* c) {
  while (!c->dead && !c->finish) switch (c->k) {
    case K::Http:
      if (!parse_http(c)) return;
      break;
    case K::Ws:
      if (!parse_ws(c)) return;
      break;
    case K::Prove:
      if (c->in.size() < 32) return;
      {
        std::lock_guard<std::mutex> l(g_sh.mu);
        if (g_sh.key.empty() || !same(c->in.substr(0, 32), hmac_sha256(g_sh.key, "ccr-join" + c->nonce)))
          throw Bad{"wrong key"};
      }
      c->in.erase(0, 32);
      c->k = K::Http;
      c->until = now() + 10000;
      break;
    case K::Challenge:
      if (c->in.size() < 20) return;
      if (c->in.compare(0, 4, "CCR1")) throw Bad{"not a game"};
      c->out += hmac_sha256(c->to.key, "ccr-join" + c->in.substr(4, 16)) + c->held;
      c->held.clear();
      c->in.erase(0, 20);
      c->ready = true;
      c->k = c->stream ? K::Pipe : K::Fetch;
      c->until = now() + (c->stream ? 60000 : 6000);
      break;
    case K::Fetch: {
      size_t h = c->in.find("\r\n\r\n"), l = c->in.find("Content-Length: ");
      if (c->in.size() > 16384) throw Bad{"oversized answer"};
      if (h == string::npos || l > h || c->in.size() < h + 4 + strtoul(c->in.c_str() + l + 16, nullptr, 10)) return;
      fetched(c);
      return;
    }
    case K::Pipe:
      if (!c->local && c->in.size() >= 2 && (u8)c->in[0] == 0x88) c->saw_close = true;
      if (c->peer) {
        (c->peer->ready ? c->peer->out : c->peer->held) += c->in;
        c->until = c->peer->until = now() + 60000;
      }
      c->in.clear();
      return;
    default:
      return;
  }
}

void lost(Conn* c, const char* why) {
  if (c->dead) return;
  c->dead = true;
  if (why) rt_log("multiplayer: connection closed: %s", why);
  Conn* p = c->peer;
  c->peer = nullptr;
  if (p) {
    p->peer = nullptr;
    if (c->k == K::Pipe || c->stream) {
      if (!c->local && p->local && !p->dead && !p->finish && !c->saw_close) {
        ws_send(p, "\x0f\xa0", 8);  // CloseCode.LobbyKilled (4000)
        g_host_left.store(true);
      }
      p->finish = true;
      p->until = now() + 3000;
    } else if (!c->local) reply(p, refuse(No::Now));
    else p->dead = true;
  }
}

void accept_on(Sock l, int kind) {
  sockaddr_in a{};
  SockLen n = sizeof a;
  Sock s = accept(l, (sockaddr*)&a, &n);
  if (s == kBadSock) return;
  u32 ip = ntohl(a.sin_addr.s_addr);
  if (g_dedicated) {
    size_t per_ip = 0;
    for (auto& c : g_conns)
      if (!c->dead && c->peer_ip == ip) per_ip++;
    if (g_conns.size() >= g_cfg.max_clients || per_ip >= g_cfg.max_per_ip) {
      sock_close(s);
      return;
    }
  } else {
    size_t guests = 0;
    for (auto& c : g_conns) guests += !c->local;
    if ((kind && guests >= 40) || (kind == 1 && !private_ip(ip))) {
      sock_close(s);
      return;
    }
  }
  sock_nosigpipe(s);
  sock_nonblock(s);
  sock_nodelay(s);
  auto c = std::make_unique<Conn>();
  c->s = s;
  c->peer_ip = ip;
  c->local = (!kind && !g_dedicated);
  c->internet = (kind == 2);
  c->until = now() + 10000;
  if (kind == 2) {
    c->k = K::Prove;
    c->nonce = random_bytes(16);
    c->out = "CCR1" + c->nonce;
    c->until = now() + 5000;
  }
  g_conns.push_back(std::move(c));
}

void answer_search() {
  char b[64];
  sockaddr_in a{};
  SockLen l = sizeof a;
  int n;
  while ((n = (int)recvfrom(g_udp, b, sizeof b, 0, (sockaddr*)&a, &l)) > 0 || (n < 0 && sock_connreset())) {
    l = sizeof a;
    if (n != 25 || memcmp(b, "CCR?", 4) ||
        !private_ip(ntohl(a.sin_addr.s_addr)))
      continue;
    string code(b + 21, 4);
    auto it = g_rooms.find(code);
    if (g_rules.tag != string(b + 12, 9)) {
      // Report only an exact lobby match. Never offer an incompatible host to quick match.
      if (it != g_rooms.end()) {
        string r = "CCR-" + string(b + 4, 8);
        sendto(g_udp, r.data(), (int)r.size(), 0, (sockaddr*)&a, sizeof a);
      }
      continue;
    }
    bool have = (code == "----") ? (!!quick_room() || g_dedicated) : (it != g_rooms.end());
    Sock tcp_sock = g_dedicated ? g_gate : g_lan;
    if (!have || tcp_sock == kBadSock) continue;
    int p = port_of(tcp_sock);
    string r = "CCR!" + string(b + 4, 8);
    r += (char)(p >> 8);
    r += (char)p;
    sendto(g_udp, r.data(), (int)r.size(), 0, (sockaddr*)&a, sizeof a);
  }
}

void run_searches() {
  for (auto it = g_search.begin(); it != g_search.end();) {
    Search& q = *it;
    bool alive = false;
    for (auto& c : g_conns) alive |= (c.get() == q.who && !c->dead);
    bool done = !alive;
    char b[64];
    sockaddr_in a{};
    SockLen l = sizeof a;
    int n;
    if (alive && q.s != kBadSock && now() >= q.next) {
      q.next = now() + 300;
      string m = "CCR?" + q.id + g_rules.tag + (q.quick ? "----" : q.code);
      std::vector<u32> to = {static_cast<u32>(loopback_only() ? INADDR_LOOPBACK : INADDR_BROADCAST)};
      if (!loopback_only())
        for (u32 ip : own_ips()) to.push_back(ip | 255);
      for (u32 ip : to) {
        sockaddr_in d = addr(ip, kLanPort);
        sendto(q.s, m.data(), (int)m.size(), 0, (sockaddr*)&d, sizeof d);
      }
    }
    while (!done && q.s != kBadSock &&
           ((n = (int)recvfrom(q.s, b, sizeof b, 0, (sockaddr*)&a, &l)) > 0 || (n < 0 && sock_connreset()))) {
      l = sizeof a;
      if (n == 12 && !memcmp(b, "CCR-", 4) && !memcmp(b + 4, q.id.data(), 8)) {
        q.incompatible = true;  // A compatible host with the same code still takes precedence.
        continue;
      }
      if (n != 14 || memcmp(b, "CCR!", 4) || memcmp(b + 4, q.id.data(), 8)) continue;
      Remote r;
      r.to = addr(ntohl(a.sin_addr.s_addr), (u8)b[12] << 8 | (u8)b[13]);
      fetch(q.who, r, q.quick ? "/matchmaking/match" : "/gameLobby/join", q.body, q.player_name);
      done = true;
    }
    if (!done && now() >= q.until) {
      done = true;
      if (q.online) fetch(q.who, q.remote, "/gameLobby/join", q.body, q.player_name);
      else if (q.quick) {
        auto r = make_room(true);
        reply(q.who, r ? admit(r, true, q.who, q.player_name) : refuse(No::Now));
      } else if (q.incompatible) {
        g_incompatible = true;
        reply(q.who, refuse(No::Version));
      } else {
        reply(q.who, refuse(No::Code));
      }
    }
    if (done) {
      if (q.s != kBadSock) sock_close(q.s);
      it = g_search.erase(it);
    } else {
      ++it;
    }
  }
}

void tidy() {
  for (auto it = g_tickets.begin(); it != g_tickets.end();)
    it = it->second.until < now() ? g_tickets.erase(it) : std::next(it);
  for (auto it = g_sessions.begin(); it != g_sessions.end();)
    it = it->second.until < now() ? g_sessions.erase(it) : std::next(it);
  for (auto it = g_rooms.begin(); it != g_rooms.end();) {
    bool keep = !it->second->clients.empty();
    for (auto& [t, k] : g_tickets) keep |= (k.room == it->second);
    it = keep ? std::next(it) : g_rooms.erase(it);
  }
  if (g_dedicated) return;
  bool want = false;
  {
    std::lock_guard<std::mutex> l(g_sh.mu);
    if (g_rooms.empty() && g_sh.want) {
      g_sh.want = false;
      g_sh.state = MpOnline::Off;
      wake_online();
    }
    want = g_sh.want;
  }
  if (g_rooms.empty()) shut(g_lan), shut(g_udp);
  if (want && g_net_sock == kBadSock) {
    g_net_sock = listen_on(any_ip(), kMpOnlinePort);
    if (g_net_sock == kBadSock) {
      rt_log("multiplayer: port %d is in use", kMpOnlinePort);
      std::lock_guard<std::mutex> l(g_sh.mu);
      g_sh.want = false;
      g_sh.state = MpOnline::Failed;
    }
  }
  if (!want) {
    shut(g_net_sock);
    for (auto& c : g_conns)
      if (c->internet && !c->room) c->dead = true;
  }
}

void turn() {
  std::vector<PollFd> p;
  std::vector<Conn*> who;
  auto put = [&](Sock s, short e, Conn* c) {
    if (s != kBadSock) p.push_back({s, e, 0}), who.push_back(c);
  };
  put(g_gate, kPollIn, nullptr);
  put(g_lan, kPollIn, nullptr);
  put(g_net_sock, kPollIn, nullptr);
  put(g_udp, kPollIn, nullptr);
  for (auto& q : g_search) put(q.s, kPollIn, nullptr);
  for (auto& c : g_conns) {
    bool full = c->peer && c->peer->out.size() + c->peer->held.size() > (1 << 18);
    put(c->s, (short)((c->k == K::Dial || !c->out.empty() ? kPollOut : 0) | (c->k == K::Dial || full ? 0 : kPollIn)),
        c.get());
  }
  Clock t = now(), next = t + 250;
  for (auto& [c, r] : g_rooms) next = std::min(next, r->due());
  for (auto& q : g_search) next = std::min(next, std::min(q.next, q.until));
  sock_poll(p.data(), p.size(), next > t ? (int)(next - t) : 0);
  for (size_t i = 0; i < p.size(); i++) {
    if (!p[i].revents) continue;
    Conn* c = who[i];
    if (!c) {
      if (p[i].fd == g_gate) accept_on(g_gate, 0);
      else if (p[i].fd == g_lan) accept_on(g_lan, 1);
      else if (p[i].fd == g_net_sock) accept_on(g_net_sock, 2);
      else if (p[i].fd == g_udp) answer_search();
      continue;
    }
    if (c->dead) continue;
    if (c->k == K::Dial) {
      int err = 0;
      SockLen elen = sizeof err;
      getsockopt(c->s, SOL_SOCKET, SO_ERROR, (char*)&err, &elen);
      if ((p[i].revents & (POLLERR | POLLHUP)) || err) {
        lost(c, "the other PC cannot be reached");
        continue;
      }
      if (c->to.key.empty()) c->out = c->held, c->held.clear(), c->ready = true, c->k = c->stream ? K::Pipe : K::Fetch;
      else c->k = K::Challenge;
      c->until = now() + (c->k == K::Pipe ? 60000 : 6000);
      continue;
    }
    if (p[i].revents & (kPollIn | POLLHUP | POLLERR)) {
      char b[16384];
      int n = (int)recv(c->s, b, sizeof b, 0);
      if (n > 0) {
        if (c->finish) continue;
        c->in.append(b, n);
        try {
          process_data(c);
        } catch (const Bad& e) {
          lost(c, e.why);
        }
      } else if (n == 0 || !sock_wouldblock()) {
        lost(c, nullptr);
      }
    }
  }
  for (auto& [c, r] : std::map<string, std::shared_ptr<Lobby>>(g_rooms)) r->tick();
  run_searches();
  for (auto& c : g_conns) {
    if (c->dead) continue;
    if (!c->out.empty() && c->k != K::Dial) {
      int n = (int)send(c->s, c->out.data(), (int)std::min<size_t>(c->out.size(), 1 << 16), kSendFlags);
      if (n > 0) c->out.erase(0, n);
      else if (!sock_wouldblock()) {
        lost(c.get(), nullptr);
        continue;
      }
    }
    if (c->finish && c->out.empty()) {
      shutdown(c->s, kShutWr);
      lost(c.get(), nullptr);
    } else if (now() > c->until) {
      lost(c.get(), "no answer");
    }
  }
  for (bool again = true; again;) {
    again = false;
    for (auto& c : g_conns)
      if (c->dead && c->room) {
        auto r = std::move(c->room);
        c->room = nullptr;
        r->leave(c->index);
        again = true;
      }
  }
  for (auto& c : g_conns)
    if (c->dead) {
      if (c->peer) {
        c->peer->peer = nullptr;
        c->peer->dead = true;
      }
      sock_close(c->s);
    }
  g_conns.remove_if([](auto& c) { return c->dead; });
  tidy();
}

void net_thread_fn() {
#if defined(_WIN32) && !defined(CCR_STANDALONE_MP)
  timeBeginPeriod(1);
#endif
  for (;;) {
    try {
      turn();
    } catch (const Bad& e) {
      rt_log("multiplayer: %s", e.why);
    } catch (const std::exception& e) {
      rt_log("multiplayer: %s", e.what());
    }
  }
}

const char* const k32 = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
char check_byte(const string& code, const string& d) { return sha256_raw(code + d)[0]; }

std::mutex g_start_mu;
bool g_started = false;
}  // namespace

uint16_t mp_start_with_defs(const char* defs_path, uint16_t gate_port) {
  std::lock_guard<std::mutex> l(g_start_mu);
  if (g_started) return g_port;
  if (!sock_init() || !load_rules(defs_path, 0)) return 0;
  g_gate = listen_on(INADDR_LOOPBACK, gate_port, true);
  if (g_gate == kBadSock) {
    rt_log("multiplayer: no loopback port %u, error %d", (unsigned)gate_port, sock_err());
    return 0;
  }
  g_port = (u16)port_of(g_gate);
  g_started = true;
  {
    std::lock_guard<std::mutex> sl(g_sh.mu);
    g_sh.target_port = kMpOnlinePort;
  }
  rt_log("multiplayer: in-process server listening on 127.0.0.1:%u (tag=%s)", g_port, g_rules.tag.c_str());
  std::thread(net_thread_fn).detach();
  std::thread(online_thread_fn).detach();
  return g_port;
}

uint16_t mp_start() {
#if defined(_WIN32) && !defined(CCR_STANDALONE_MP) && !defined(CCR_TEST)
  if (mp_get_server().empty()) {
    if (const wchar_t* env = _wgetenv(L"CCR_SAVE_DIR"); env && *env) {
      mp_set_save_dir(rt_utf8(env));
    } else {
      static const GUID kLocalAppDataLow = {0xA520A1A4, 0x1780, 0x4FF6, {0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16}};
      PWSTR p = nullptr;
      if (SUCCEEDED(SHGetKnownFolderPath(kLocalAppDataLow, 0, nullptr, &p)) && p) {
        std::wstring dir = std::wstring(p) + L"\\SEGA\\ChuChu Rocket! Universe";
        CoTaskMemFree(p);
        mp_set_save_dir(rt_utf8(dir.c_str()));
      }
    }
  }
#endif
  return mp_start_with_defs(nullptr, 0);
}

void mp_set_save_dir(const std::string& dir) {
  string d = dir;
  while (!d.empty() && (d.back() == '/' || d.back() == '\\')) d.pop_back();
  std::lock_guard<std::mutex> l(g_sh.mu);
  g_sh.save_dir = d;
  if (d.empty()) return;
  if (FILE* f = open_saved(d + "/player_name.txt", false)) {
    char buf[128] = {};
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[nr] = '\0';
    for (size_t i = 0; i < nr; ++i) {
      if (buf[i] == '\r' || buf[i] == '\n') { buf[i] = '\0'; break; }
    }
    string clean = sanitize_player_name(buf);
    if (!clean.empty()) g_sh.player_name = clean;
  }
  if (const char* env = getenv("CCR_PLAYER_NAME"); env && *env) {
    string clean = sanitize_player_name(env);
    if (!clean.empty()) g_sh.player_name = clean;
  }
  if (getenv("CCR_LAN")) return;
  if (FILE* f = open_saved(d + "/multiplayer_server.txt", false)) {
    char buf[256] = {};
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[nr] = '\0';
    for (size_t i = 0; i < nr; ++i) {
      if (buf[i] == '\r' || buf[i] == '\n') { buf[i] = '\0'; break; }
    }
    bool ok = false;
    string norm = normalize_server_addr(buf, &ok);
    if (ok) {
      g_sh.dedicated_server = norm;
      if (!norm.empty()) rt_log("multiplayer: loaded saved dedicated server %s", norm.c_str());
    }
  }
}

bool mp_set_server(const std::string& addr) {
  bool ok = false;
  string norm = normalize_server_addr(addr, &ok);
  if (!ok) return false;
  string path;
  {
    std::lock_guard<std::mutex> l(g_sh.mu);
    g_sh.dedicated_server = norm;
    if (!g_sh.save_dir.empty()) path = g_sh.save_dir + "/multiplayer_server.txt";
  }
  if (!path.empty()) {
    if (norm.empty()) {
      remove_saved(path);
    } else if (FILE* f = open_saved(path, true)) {
      string line = norm + "\n";
      fwrite(line.data(), 1, line.size(), f);
      fclose(f);
    }
  }
  rt_log("multiplayer: dedicated server set to %s", norm.empty() ? "local (LAN/P2P)" : norm.c_str());
  return true;
}

std::string mp_get_server() {
  std::lock_guard<std::mutex> l(g_sh.mu);
  return g_sh.dedicated_server;
}

bool mp_set_player_name(const std::string& name) {
  string trimmed = name;
  if (trimmed.rfind("T:", 0) == 0) trimmed.erase(0, 2);
  string out;
  out.reserve(24);
  for (unsigned char ch : trimmed) {
    if (ch < 0x20 || ch == 0x7f || ch == ',' || ch == '|') continue;
    out.push_back((char)ch);
    if (out.size() >= 24) break;
  }
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  while (!out.empty() && out.back() == ' ') out.pop_back();
  if (!out.empty() && profanity_contains(out)) return false;

  string path;
  {
    std::lock_guard<std::mutex> l(g_sh.mu);
    g_sh.player_name = out;
    if (!g_sh.save_dir.empty()) path = g_sh.save_dir + "/player_name.txt";
  }
  if (!path.empty()) {
    if (out.empty()) {
      remove_saved(path);
    } else if (FILE* f = open_saved(path, true)) {
      string line = out + "\n";
      fwrite(line.data(), 1, line.size(), f);
      fclose(f);
    }
  }
  rt_log("multiplayer: player name set to %s", out.empty() ? "(default)" : out.c_str());
  return true;
}

std::string mp_get_player_name() {
  std::lock_guard<std::mutex> l(g_sh.mu);
  return g_sh.player_name;
}

void mp_online(bool on) {
  {
    std::lock_guard<std::mutex> l(g_sh.mu);
    if (on == g_sh.want) return;
    g_sh.want = on;
    g_sh.state = on ? MpOnline::Opening : MpOnline::Off;
    g_sh.ip = 0;
    if (on) g_sh.key = random_bytes(8);
  }
  wake_online();
}

MpOnline mp_state() {
  std::lock_guard<std::mutex> l(g_sh.mu);
  return g_sh.state;
}

std::string mp_invite(const std::string& code) {
  string d;
  {
    std::lock_guard<std::mutex> l(g_sh.mu);
    if (!g_sh.want || !g_sh.ip || code.size() != 4) return "";
    for (int s = 24; s >= 0; s -= 8) d += (char)(g_sh.ip >> s);
    d += (char)(g_sh.port >> 8);
    d += (char)g_sh.port;
    d += g_sh.key;
  }
  d += check_byte(code, d);
  string r = code;
  for (int i = 0; i < 24; i++) {
    if (i % 6 == 0) r += '-';
    int bit = i * 5;
    u32 v = (u32)(u8)d[bit / 8] << 8 | (bit / 8 + 1 < 15 ? (u8)d[bit / 8 + 1] : 0);
    r += k32[(v >> (11 - bit % 8)) & 31];
  }
  return r;
}

std::string mp_accept(const std::string& text) {
  string plain;
  auto letter = [](char c) { return c >= 'A' && c <= 'Z'; };
  auto word = [](char c) { return isalnum((u8)c) || c == '-'; };
  for (size_t i = 0; i < text.size() && i < 4096;) {
    size_t e = i;
    while (e < text.size() && word(text[e])) e++;
    string t = text.substr(i, e - i);
    i = e + 1;
    for (auto& c : t) c = (char)toupper((u8)c);
    if (t.size() < 4 || !std::all_of(t.begin(), t.begin() + 4, letter)) continue;
    if (t.size() == 4) {
      if (text.substr(e - 4, 4) == t) plain = t;
      continue;
    }
    if (t.size() == 28 && t.find('-') == string::npos) {
      t = t.substr(0, 4) + "-" + t.substr(4, 6) + "-" + t.substr(10, 6) + "-" + t.substr(16, 6) + "-" + t.substr(22, 6);
    }
    if (t.size() != 32) continue;
    string d(15, 0);
    bool ok = true;
    for (int k = 0, p = 4; k < 24 && ok; k++) {
      if (k % 6 == 0) ok = (t[p++] == '-');
      const char* q = ok && t[p] ? strchr(k32, t[p++]) : nullptr;
      if (!(ok = (ok && q))) break;
      for (int b = 0; b < 5; b++)
        if (((q - k32) >> (4 - b)) & 1) d[(k * 5 + b) / 8] |= (char)(128 >> ((k * 5 + b) % 8));
    }
    string code = t.substr(0, 4), body = d.substr(0, 14);
    if (!ok || check_byte(code, body) != d[14]) continue;
    Remote r;
    r.to = addr((u32)(u8)d[0] << 24 | (u32)(u8)d[1] << 16 | (u32)(u8)d[2] << 8 | (u32)(u8)d[3],
                (u8)d[4] << 8 | (u8)d[5]);
    r.key = d.substr(6, 8);
    std::lock_guard<std::mutex> l(g_sh.mu);
    if (g_sh.invites.size() > 32) g_sh.invites.clear();
    g_sh.invites[code] = r;
    return code;
  }
  return plain;
}

void mp_play_level(const std::string& level) {
  std::lock_guard<std::mutex> l(g_level_mu);
  g_level = level;
}

bool mp_take_host_left() { return g_host_left.exchange(false); }
bool mp_take_incompatible() { return g_incompatible.exchange(false); }

void mp_stop_dedicated() { g_dedicated_stop.store(true); }

int mp_run_dedicated(const MpServerConfig& cfg) {
  if (!sock_init()) return 1;
#ifdef CCR_STANDALONE_MP
  g_mp_quiet = cfg.quiet;
#endif
  g_cfg = cfg;
  g_dedicated = true;
  g_dedicated_stop.store(false);
  if (!load_rules(cfg.defs_path.empty() ? nullptr : cfg.defs_path.c_str(), cfg.round_seconds)) return 2;

  g_gate = listen_on(cfg.local_only ? INADDR_LOOPBACK : INADDR_ANY, cfg.port, true);
  if (g_gate == kBadSock) {
    rt_log("server: cannot bind TCP port %u, error %d", (unsigned)cfg.port, sock_err());
    return 3;
  }
  g_port = (u16)port_of(g_gate);
  if (cfg.lan_broadcast && !cfg.local_only) host_lan();

  std::thread mapper;
  if (cfg.open_port && !cfg.local_only) {
    {
      std::lock_guard<std::mutex> l(g_sh.mu);
      g_sh.quit = false;
      g_sh.want = true;
      g_sh.state = MpOnline::Opening;
      g_sh.target_port = g_port;
      g_sh.key = random_bytes(8);
    }
    mapper = std::thread(online_thread_fn);
    wake_online();
  }

  rt_log("server: listening on %s:%u (tag=%s, max_rooms=%u, max_clients=%u, per_ip=%u)",
         cfg.local_only ? "127.0.0.1" : "0.0.0.0", g_port, g_rules.tag.c_str(),
         cfg.max_rooms, cfg.max_clients, cfg.max_per_ip);

  Clock stop_at = cfg.run_seconds > 0 ? now() + (Clock)cfg.run_seconds * 1000 : 0;
  while (!g_dedicated_stop.load() && (!stop_at || now() < stop_at)) {
    try {
      turn();
    } catch (const Bad& e) {
      rt_log("server: %s", e.why);
    } catch (const std::exception& e) {
      rt_log("server: %s", e.what());
    }
  }

  if (mapper.joinable()) {
    {
      std::lock_guard<std::mutex> l(g_sh.mu);
      g_sh.want = false;
      g_sh.quit = true;
    }
    wake_online();
    mapper.join();
  }
  for (auto& c : g_conns) sock_close(c->s);
  g_conns.clear();
  for (auto& q : g_search)
    if (q.s != kBadSock) sock_close(q.s);
  g_search.clear();
  g_rooms.clear();
  g_tickets.clear();
  shut(g_gate);
  shut(g_lan);
  shut(g_udp);
  shut(g_net_sock);
  g_dedicated = false;
  rt_log("server: stopped");
  return 0;
}
