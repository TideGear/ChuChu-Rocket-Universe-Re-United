// The lobby server and its connections, on one thread inside the game.
//
// The game believes it talks to SEGA's servers, but its address is replaced (net.cpp) with a loopback port served here.
// Creating a game runs the lobby on this PC. Joining one passes the game's requests on to the friend's PC.
//   LAN     TCP and UDP 27890. A joining PC broadcasts the four letters and the PC with that lobby answers.
//   Online  TCP 27891, open only while the host has chosen Online. A connection must first prove, by HMAC over a fresh
//           challenge, that it holds the random key in the invitation. Traffic is not encrypted.
// The lobby logic follows tools/lan_server.py, which the cut-level previews and the protocol tests still use.
#include "multiplayer.h"
#include "rt.h"
#include <ws2tcpip.h>
#include <bcrypt.h>
#include <mmsystem.h>
#include <math.h>
#include <time.h>
#include <algorithm>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string_view>
#include <vector>

namespace {
using s64 = int64_t; using std::string; using Clock = ULONGLONG;
constexpr int kLanPort = 27890, kSteps = 3, kFps = 60 / kSteps; constexpr u32 kPlaceArrow = 0xD09CD371;   // GameModeBattle.ProcessQueue compares the gameplay id
Clock now() { return GetTickCount64(); }
#ifdef CCR_TEST
const char* test_env(const char* n) { return getenv(n); }
#else
const char* test_env(const char*) { return nullptr; }
#endif
bool loopback_only() { static bool b = test_env("CCR_NET_LOOPBACK"); return b; }   // tests must not open the network or raise a firewall prompt

// ---------------------------------------------------------------- crypto
string random_bytes(size_t n) { string s(n, 0); if (BCryptGenRandom(nullptr, (PUCHAR)s.data(), (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) { rt_log("multiplayer: no random numbers"); abort(); } return s; }
string digest(const wchar_t* alg, const string& data, const string* key = nullptr) {
  BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_HASH_HANDLE h = nullptr; string out(alg[3] == L'1' ? 20 : 32, 0);
  bool ok = !BCryptOpenAlgorithmProvider(&a, alg, nullptr, key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0) && !BCryptCreateHash(a, &h, nullptr, 0, key ? (PUCHAR)key->data() : nullptr, key ? (ULONG)key->size() : 0, 0)
    && !BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) && !BCryptFinishHash(h, (PUCHAR)out.data(), (ULONG)out.size(), 0);
  if (h) BCryptDestroyHash(h); if (a) BCryptCloseAlgorithmProvider(a, 0); if (!ok) { rt_log("multiplayer: hashing failed"); abort(); } return out;
}
bool same(const string& a, const string& b) { u8 d = a.size() != b.size(); for (size_t i = 0; i < a.size() && i < b.size(); i++) d |= a[i] ^ b[i]; return !d; }
string hex(const string& s) { string r; char b[3]; for (u8 c : s) { snprintf(b, 3, "%02x", c); r += b; } return r; }
string base64(const string& s) {
  const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; string r;
  for (size_t i = 0; i < s.size(); i += 3) { u32 v = (u8)s[i] << 16 | (i + 1 < s.size() ? (u8)s[i + 1] << 8 : 0) | (i + 2 < s.size() ? (u8)s[i + 2] : 0); for (int j = 0; j < 4; j++) r += i + j > s.size() ? '=' : t[v >> (18 - 6 * j) & 63]; }
  return r;
}
std::mt19937& rng() { static std::mt19937 g([] { string s = random_bytes(4); u32 v; memcpy(&v, s.data(), 4); return v; }()); return g; }

// ---------------------------------------------------------------- the game's message format (see tools/lan_protocol.py)
struct Bad { const char* why; };
struct V { bool set = false; u64 n = 0; float f = 0; string s; std::vector<V> a; };
V U(u64 n) { V v; v.set = true; v.n = n; return v; }
V B(bool b) { V v; v.set = b; return v; }
V S(string s) { V v; v.set = true; v.s = std::move(s); return v; }
V A(std::vector<V> a) { V v; v.set = true; v.a = std::move(a); return v; }
using Kinds = std::vector<string>;
const Kinds& kinds(const string& name) {
  static const std::map<string, Kinds> all = [] {
    const std::pair<const char*, const char*> t[] = {{"Definitions", "*Pack *BonusDef Rules *Region"}, {"Pack", "*Level z u"}, {"Level", "s s"}, {"BonusDef", "z f f b b b *Odds"}, {"Odds", "u *f"}, {"Rules", "u u u f u z u"}, {"Region", "z s s"},
      {"JoinRequest", "*Ping s"}, {"Ping", "s u"}, {"LoginResult", "Error s z"}, {"LobbyResult", "Error s s s"}, {"MatchResult", "Error s s s s s"}, {"Error", "z u s s z"}, {"LobbyJoin", "s DevJoin s *s"}, {"DevJoin", "s s"},
      {"LobbyDetails", "s Settings *Player *Team u u"}, {"Settings", "u u b"}, {"Player", "u s u b *s b"}, {"Team", "u *u u"}, {"LobbySettingsUpdate", "Settings"}, {"LobbyTeamUpdate", "*Team"}, {"LobbyPlayerJoin", "Player u"},
      {"LobbyPlayerUpdate", "Player"}, {"LobbyPlayerLeave", "u"}, {"LobbyPlayerKick", "u"}, {"LobbyHostChange", "u"}, {"LobbyStartGame", ""}, {"BattleLoad", "s"}, {"BattleReady", ""}, {"BattleStart", "u u u u"},
      {"BattleServerUpdate", "u *Command u *Bonus *u"}, {"BattleClientUpdate", "u *Command *Activate"}, {"Command", "u u u u u u"}, {"Activate", "u *Score u"}, {"Bonus", "u u u u u b u"}, {"BattleServerSynchronise", ""},
      {"BattleClientSynchronise", ""}, {"BattleFinish", ""}, {"BattleScores", "*Score"}, {"Score", "u u"}, {"BattleResult", "*Score *Score b"}};
    std::map<string, Kinds> m; for (auto& [n, k] : t) { Kinds& v = m[n]; for (const char* p = k; *p;) { size_t l = strcspn(p, " "); v.emplace_back(p, l); p += l + (p[l] == ' '); } } return m;
  }();
  return all.at(name);
}
const std::map<string, int>& ids() {
  static const std::map<string, int> m = {{"LobbyJoin", -48401920}, {"LobbyDetails", -139057748}, {"LobbySettingsUpdate", 1410661410}, {"LobbyTeamUpdate", 1567066588}, {"LobbyPlayerJoin", 810135553}, {"LobbyPlayerUpdate", 1466872288},
    {"LobbyPlayerLeave", -654059840}, {"LobbyPlayerKick", 810159389}, {"LobbyHostChange", 1436169166}, {"LobbyStartGame", -647134114}, {"BattleLoad", -248034850}, {"BattleReady", 906097579}, {"BattleStart", 907468394},
    {"BattleServerUpdate", 227910372}, {"BattleClientUpdate", 1179836780}, {"BattleServerSynchronise", -962669764}, {"BattleClientSynchronise", 814442932}, {"BattleFinish", 1979757451}, {"BattleScores", -1948533991}, {"BattleResult", -1975193835}};
  return m;
}
string varint(u64 n) { string r; for (; n >= 128; n >>= 7) r += (char)(128 | (n & 127)); return r += (char)n; }
string encode(const string& name, const std::vector<V>& f);
string enc(const string& k, const V& v, bool element) {
  if (k == "u") return varint(v.n);
  if (k == "z") return varint(v.n << 1 ^ (u64)((s64)v.n >> 63));
  if (k == "b") return "";
  if (k == "s") return varint(v.s.size() + 1) + v.s;
  if (k == "f") return string((const char*)&v.f, 4);
  if (k[0] == '*') { string r = varint(v.a.size()), sub = k.substr(1); for (auto& e : v.a) r += enc(sub, e, true); return r; }
  string d = encode(k, v.a); return varint(d.size() + element) + d;                                                           // in an array, length 0 means null
}
string encode(const string& name, const std::vector<V>& f) { auto& k = kinds(name); string r; for (size_t i = 0; i < f.size(); i++) if (f[i].set) r += varint(i) + enc(k[i], f[i], false); return r; }
string packet(const string& name, const std::vector<V>& f) { return varint((u32)ids().at(name)) + encode(name, f); }
struct Reader {
  std::string_view d; size_t p = 0;
  std::string_view take(u64 n) { if (n > d.size() - p) throw Bad{"truncated field"}; p += n; return d.substr(p - n, n); }
  u64 number() { u64 n = 0; for (int s = 0; s < 64; s += 7) { u8 x = take(1)[0]; n |= (u64)(x & 127) << s; if (x < 128) return n; } throw Bad{"oversized number"}; }
  V value(const string& k, bool element = false) {
    V v; v.set = true;
    if (k == "u") v.n = number(); else if (k == "z") { u64 n = number(); v.n = n >> 1 ^ -(n & 1); } else if (k == "b") {}
    else if (k == "s") { u64 n = number(); if (n) v.s = take(n - 1); else v.set = false; } else if (k == "f") memcpy(&v.f, take(4).data(), 4);
    else if (k[0] == '*') { u64 n = number(); if (n > 1024) throw Bad{"oversized array"}; string sub = k.substr(1); while (n--) v.a.push_back(value(sub, true)); }
    else { u64 n = number(); if (element && !n--) throw Bad{"null element"}; v.a = Reader{take(n)}.message(k); }
    return v;
  }
  std::vector<V> message(const string& name) { auto& k = kinds(name); std::vector<V> f(k.size()); while (p < d.size()) { u64 i = number(); if (i >= k.size()) throw Bad{"unknown field"}; f[i] = value(k[i]); } return f; }
};

// ---------------------------------------------------------------- the owner's rules
struct Bonus { u32 kind; float low, high; bool enabled, pause; std::vector<std::pair<u64, std::vector<float>>> odds; };
struct Rules { std::map<u64, std::vector<string>> packs; std::vector<Bonus> bonuses; u64 seconds = 0, memory = 0; float spin = 0; string tag; } g_rules;
bool load_rules() {
  wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); std::wstring path = exe; path = path.substr(0, path.rfind(L'.')) + L"_Data\\StreamingAssets\\Game Definitions\\game_definitions.bytes";
  const char* other = test_env("CCR_DEFS"); FILE* f = other ? fopen(other, "rb") : _wfopen(path.c_str(), L"rb"); if (!f) { rt_log("multiplayer: game definitions not found"); return false; }
  string d; char b[4096]; for (size_t n; d.size() < 1 << 20 && (n = fread(b, 1, sizeof b, f));) d.append(b, n); fclose(f);
  try {
    auto m = Reader{d}.message("Definitions");
    for (auto& p : m[0].a) { auto& v = g_rules.packs[p.a[2].n]; for (auto& l : p.a[0].a) v.push_back(l.a[0].s); }
    for (auto& x : m[1].a) { Bonus o{(u32)x.a[0].n, x.a[1].f, x.a[2].f, x.a[3].set, x.a[4].set, {}}; for (auto& r : x.a[6].a) { std::vector<float> w; for (auto& e : r.a[1].a) w.push_back(e.f); if (w.size() < 4) throw Bad{"bonus odds"}; o.odds.push_back({r.a[0].n, w}); } if (o.odds.empty()) throw Bad{"bonus odds"}; g_rules.bonuses.push_back(o); }
    auto& r = m[2].a; g_rules.seconds = r.at(2).n; g_rules.spin = r.at(3).f; g_rules.memory = r.at(4).n;
    for (auto& [i, v] : g_rules.packs) if (v.empty()) throw Bad{"empty map pack"};
    if (g_rules.packs.empty() || !g_rules.seconds) throw Bad{"no maps"};
  } catch (const Bad& e) { rt_log("multiplayer: cannot read the game definitions: %s", e.why); return false; } catch (const std::exception& e) { rt_log("multiplayer: cannot read the game definitions: %s", e.what()); return false; }
  if (const char* s = test_env("CCR_SECONDS")) g_rules.seconds = atoi(s);
  g_rules.tag = "1" + hex(digest(L"SHA256", d).substr(0, 4)); return true;                                                      // protocol version and definitions: both PCs must simulate the same game
}

// ---------------------------------------------------------------- connections
struct Lobby; struct Remote { sockaddr_in to{}; string key; };
enum class K { Http, Wait, Ws, Prove, Dial, Challenge, Fetch, Pipe };
struct Conn {
  SOCKET s = INVALID_SOCKET; K k = K::Http; string in, out, held; Clock until = 0; bool local = false, internet = false, finish = false, dead = false, ready = true;
  Conn* peer = nullptr; std::shared_ptr<Lobby> room; int index = -1; Remote to; string nonce, kind; bool stream = false;
};
std::list<std::unique_ptr<Conn>> g_conns; u16 g_port;
void ws_send(Conn* c, const string& data, int op = 2) {
  if (c->dead || c->finish) return; string h(1, (char)(128 | op)); size_t n = data.size();
  if (n < 126) h += (char)n; else if (n < 65536) { h += (char)126; h += (char)(n >> 8); h += (char)n; } else return;
  c->out += h + data; if (c->out.size() > 1 << 20) c->dead = true;                                                             // a client this far behind is gone
}

// ---------------------------------------------------------------- lobbies
struct Player { u64 id; string name; u64 status; bool host; V custom; bool cpu; V v() const { return A({U(id), S(name), U(status), B(host), custom, B(cpu)}); } };
struct Team { u64 id; std::vector<u64> members; u64 size; V v() const { std::vector<V> m; for (u64 i : members) m.push_back(U(i)); return A({U(id), A(m), U(size)}); } };
std::map<string, std::shared_ptr<Lobby>> g_rooms; struct Ticket { std::shared_ptr<Lobby> room; Clock until; }; std::map<string, Ticket> g_tickets;
struct Lobby {
  enum { Open, Loading, Playing, Scoring, Finished } state = Open;
  string code; bool quick; std::map<int, Conn*> clients; std::map<int, Player> players; std::vector<Team> teams; u64 pack = 0, wins = 1; bool cpus = true;
  int host = 0; u64 round = 0; Clock autostart = 0; std::set<int> ready; std::map<u64, u64> won; std::map<int, std::map<u64, u64>> scores;
  std::map<s64, std::vector<V>> commands, bonuses; std::vector<u32> recent; s64 blocked = 0, frame = -1; u64 start = 0, end = 0; Clock clock = 0;
  Lobby(string c, bool q) : code(std::move(c)), quick(q), pack(g_rules.packs.begin()->first) { for (u64 i = 0; i < 4; i++) teams.push_back({i, {}, 1}); }
  void broadcast(const char* name, const std::vector<V>& f) { string p = packet(name, f); for (auto& [i, c] : clients) ws_send(c, p); }
  V settings() const { return A({U(pack), U(wins), B(cpus)}); }
  V team_list() const { std::vector<V> t; for (auto& x : teams) t.push_back(x.v()); return A(t); }
  static V pairs(const std::map<u64, u64>& m) { std::vector<V> r; for (auto& [a, b] : m) r.push_back(A({U(a), U(b)})); return A(r); }
  int add(V custom, Conn* c) {
    int i = 0; while (players.count(i)) i++; auto t = std::find_if(teams.begin(), teams.end(), [](Team& x) { return x.members.size() < x.size; }); if (i > 3 || t == teams.end()) throw Bad{"lobby full"};
    Player p{(u64)i, (c ? "Player " : "CPU ") + std::to_string(i + 1), 1, i == host, std::move(custom), !c}; broadcast("LobbyPlayerJoin", {p.v(), U(t->id)});
    players[i] = p; t->members.push_back(i);
    if (c) {
      clients[i] = c; if (quick && clients.size() == 1) { pack = std::next(g_rules.packs.begin(), rng()() % g_rules.packs.size())->first; autostart = now() + 10000; }
      std::vector<V> all; for (auto& [j, q] : players) all.push_back(q.v()); ws_send(c, packet("LobbyDetails", {S(code), settings(), A(all), team_list(), U(1), U(i)}));
    }
    rt_log("lobby: player %d joined%s", i, c ? "" : " (CPU)"); return i;
  }
  void remove(int i) { players.erase(i); for (auto& t : teams) std::erase(t.members, (u64)i); broadcast("LobbyPlayerLeave", {U(i)}); }
  void leave(int i) {
    if (!clients.erase(i)) return; rt_log("lobby: player %d left", i); if (clients.empty()) return;                             // tidy() drops the room
    if (state == Open) remove(i); else if (players.count(i)) { players[i].status = 3; broadcast("LobbyPlayerUpdate", {players[i].v()}); }
    if (i == host) { if (players.count(i)) players[i].host = false; host = clients.begin()->first; players[host].host = true; broadcast("LobbyHostChange", {U(host)}); }
    advance();
  }
  void load() {
    state = Loading; ready.clear(); if (cpus) while (players.size() < 4) add(A({}), nullptr);
    auto& l = g_rules.packs[pack]; const string& scene = l[round++ % l.size()]; rt_log("lobby: loading %s", scene.c_str()); broadcast("BattleLoad", {S(scene)});
  }
  void advance() {
    if (state == Loading && std::all_of(clients.begin(), clients.end(), [&](auto& c) { return ready.count(c.first); })) {
      state = Playing; scores.clear(); commands.clear(); bonuses.clear(); recent.clear(); blocked = 0; frame = -1;
      FILETIME ft; GetSystemTimePreciseAsFileTime(&ft); u64 stamp = ((u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000 - 11644473600000ull;
      start = stamp + 3000; end = start + g_rules.seconds * 1000; clock = now() + 3000; broadcast("BattleStart", {U(stamp), U(start), U(end), U(kSteps)});
    }
    if (state == Scoring && std::all_of(clients.begin(), clients.end(), [&](auto& c) { return scores.count(c.first); })) {
      auto& s = scores.count(host) ? scores[host] : scores.begin()->second; for (auto& [i, o] : scores) if (o != s) { rt_log("lobby: WARNING players disagree on the scores"); break; }
      u64 best = 0, most = 0; for (auto& [t, n] : s) best = std::max(best, n); for (auto& [t, n] : s) most = std::max(most, won[t] += n == best);
      bool done = most >= wins; broadcast("BattleResult", {pairs(s), pairs(won), B(done)}); rt_log("lobby: round over%s", done ? ", match finished" : "");
      if (!done) return load();                                                                                                // the client reads the next scene when its results timer expires
      state = quick ? Finished : Open; won.clear(); std::vector<int> gone; for (auto& [i, p] : players) if (!clients.count(i)) gone.push_back(i); for (int i : gone) remove(i);
    }
  }
  s64 frames() const { return (s64)((end - start) * kFps / 1000); }
  Clock due() const { return state == Playing ? clock + (Clock)((frame + 1) * 1000 / kFps) : state == Open && autostart ? autostart : ~0ull; }
  void tick() {
    if (state == Open && autostart && now() >= autostart) { autostart = 0; load(); }
    while (state == Playing && now() >= due()) {
      if (frame + 1 >= frames()) { state = Scoring; broadcast("BattleFinish", {}); return; }
      frame++; std::vector<V> here; for (auto& [i, c] : clients) here.push_back(U(i));
      auto take = [&](auto& m) { auto it = m.find(frame); if (it == m.end()) return A({}); V v = A(std::move(it->second)); m.erase(it); return v; };
      V cmds = take(commands), bon = take(bonuses); broadcast("BattleServerUpdate", {U(frame), cmds, U(start + frame * 1000 / kFps), bon, A(here)});
    }
  }
  // Every simulator sees the pink mouse. Schedule one common roulette on the next unsent frame, never retroactively on the reported one.
  void activate(u64 team, const std::vector<V>& s, s64 target) {
    s64 f = frame + 1;
    if (target < blocked || s.empty() || team > 3) {
      rt_log("lobby: bonus refused (target=%lld blocked=%lld scores=%zu team=%llu)", target, blocked, s.size(), team);
      return;
    }
    u64 mine = 0; for (auto& x : s) if (x.a[0].n == team) mine = x.a[1].n;
    size_t rank = std::min<size_t>(3, std::count_if(s.begin(), s.end(), [&](auto& x) { return x.a[1].n > mine; })); double left = (end - start) / 1000. - (double)f / kFps;
    std::vector<const Bonus*> pick; std::vector<double> w;
    for (auto& b : g_rules.bonuses) if (b.enabled && !std::count(recent.begin(), recent.end(), b.kind)) { auto* row = &b.odds[0]; bool any = false; for (auto& o : b.odds) if (o.first >= left && (!any || o.first < row->first)) row = &o, any = true; pick.push_back(&b); w.push_back(row->second[rank]); }
    double sum = 0; for (double x : w) sum += x;
    if (!(sum > 0)) {
      rt_log("lobby: bonus refused (no odds)");
      return;
    }
    const Bonus& b = *pick[std::discrete_distribution<int>(w.begin(), w.end())(rng())];
    recent.push_back(b.kind); while (recent.size() > g_rules.memory) recent.erase(recent.begin());
    u64 spin = llround(60 * g_rules.spin), effect = llround(60 * std::uniform_real_distribution<double>(b.low, std::max(b.low, b.high))(rng()));
    end += llround((spin + (b.pause ? effect : 0)) * 1000 / 60.); blocked = f + (s64)(spin + effect) / kSteps; bonuses[f] = {A({U(team), U(b.kind), U(f), U(spin), U(effect), B(b.pause), U(end)})};
    rt_log("lobby: bonus %d (0x%08x) team %llu frame %lld spin %llu effect %llu", (int)b.kind, b.kind, team, f, spin, effect);
  }
  void receive(int i, const string& name, std::vector<V> f) {
    if (state == Open && i == host) {
      if (name == "LobbySettingsUpdate" && f[0].set) { auto& s = f[0].a; if (g_rules.packs.count(s[0].n) && s[1].n >= 1 && s[1].n <= 3) { pack = s[0].n; wins = s[1].n; cpus = s[2].set; broadcast("LobbySettingsUpdate", {settings()}); } }
      else if (name == "LobbyTeamUpdate") {
        std::vector<Team> t; std::vector<u64> all, here; u64 size = 0; bool ok = f[0].a.size() == 4;
        for (auto& x : f[0].a) { Team n{x.a[0].n, {}, x.a[2].n}; for (auto& m : x.a[1].a) n.members.push_back(m.n), all.push_back(m.n); ok = ok && n.id == t.size() && n.size <= 2 && n.members.size() <= n.size; size += n.size; t.push_back(n); }
        for (auto& [j, p] : players) here.push_back(j); std::sort(all.begin(), all.end()); if (ok && size == 4 && all == here) { teams = t; broadcast("LobbyTeamUpdate", {team_list()}); }
      } else if (name == "LobbyStartGame") { if (cpus || clients.size() >= 2) load(); }
      else if (name == "LobbyPlayerKick") { int j = (int)f[0].n; if (j != i && clients.count(j)) { Conn* c = clients[j]; ws_send(c, "\x0f\xa1", 8); c->finish = true; } }
    } else if (name == "BattleReady" && state == Loading) { ready.insert(i); advance(); }
    else if (name == "BattleClientUpdate" && state == Playing) {
      if (i == host) for (auto& x : f[2].a) activate(x.a[0].n, x.a[1].a, (s64)std::min<u64>(x.a[2].n, INT32_MAX));
      for (auto& c : f[1].a) if (auto& a = c.a; a[0].n == (u64)i && a[2].n == kPlaceArrow && a[1].n <= (u64)(frame + kFps) && a[3].n < 65536 && a[4].n < 4 && a[5].n < kSteps) {
        s64 at = std::max(frame + 1, (s64)a[1].n); a[1] = U(at); auto& q = commands[at]; if (q.size() < 64) { for (auto& v : a) v.set = true; q.push_back(c); }
      }
    } else if (name == "BattleScores" && state == Scoring && !f[0].a.empty() && f[0].a.size() <= 4) { auto& m = scores[i]; m.clear(); for (auto& x : f[0].a) m[x.a[0].n] = x.a[1].n; advance(); }
  }
};

// ---------------------------------------------------------------- sockets
SOCKET g_gate = INVALID_SOCKET, g_lan = INVALID_SOCKET, g_udp = INVALID_SOCKET, g_net = INVALID_SOCKET;
void shut(SOCKET& s) { if (s != INVALID_SOCKET) closesocket(s); s = INVALID_SOCKET; }
sockaddr_in addr(u32 ip, int port) { sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(ip); a.sin_port = htons((u16)port); return a; }
u32 any_ip() { return loopback_only() ? INADDR_LOOPBACK : INADDR_ANY; }
void nonblocking(SOCKET s) { u_long y = 1; ioctlsocket(s, FIONBIO, &y); }
SOCKET listen_on(u32 ip, int port) {
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) return s; BOOL y = TRUE; setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&y, sizeof y);
  sockaddr_in a = addr(ip, port); if (bind(s, (sockaddr*)&a, sizeof a) || listen(s, 16)) { shut(s); return s; } nonblocking(s); return s;
}
int port_of(SOCKET s) { sockaddr_in a{}; int n = sizeof a; getsockname(s, (sockaddr*)&a, &n); return ntohs(a.sin_port); }
bool private_ip(u32 ip) { return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 || ip >> 16 == 0xa9fe || ip >> 24 == 127; }
bool shared_ip(u32 ip) { return private_ip(ip) || ip >> 22 == (100u << 2 | 1) || !ip; }                                        // 100.64.0.0/10 is carrier-grade NAT
std::vector<u32> own_ips() {
  if (loopback_only()) return {INADDR_LOOPBACK}; char h[256] = ""; gethostname(h, sizeof h); addrinfo hint{}, *r = nullptr; hint.ai_family = AF_INET; std::vector<u32> v;
  if (!getaddrinfo(h, nullptr, &hint, &r)) { for (auto* p = r; p; p = p->ai_next) v.push_back(ntohl(((sockaddr_in*)p->ai_addr)->sin_addr.s_addr)); freeaddrinfo(r); } return v;
}
void host_lan() {
  if (g_lan != INVALID_SOCKET) return; g_lan = listen_on(any_ip(), kLanPort); if (g_lan == INVALID_SOCKET) g_lan = listen_on(any_ip(), 0);
  if (g_udp == INVALID_SOCKET) { g_udp = socket(AF_INET, SOCK_DGRAM, 0); BOOL y = TRUE; setsockopt(g_udp, SOL_SOCKET, SO_REUSEADDR, (char*)&y, sizeof y); sockaddr_in a = addr(any_ip(), kLanPort); if (bind(g_udp, (sockaddr*)&a, sizeof a)) shut(g_udp); else nonblocking(g_udp); }
  if (g_lan == INVALID_SOCKET || g_udp == INVALID_SOCKET) rt_log("multiplayer: cannot open the local network ports, error %d", WSAGetLastError());
}

// ---------------------------------------------------------------- opening the router's port (UPnP) and learning the public address
struct Shared { std::mutex mu; bool want = false; MpOnline state = MpOnline::Off; u32 ip = 0; int port = 0; string key; std::map<string, Remote> invites; } g_sh;
HANDLE g_wake_online;
string between(const string& s, const string& a, const string& b, size_t from = 0) { size_t i = s.find(a, from); if (i == string::npos) return ""; i += a.size(); size_t j = s.find(b, i); return j == string::npos ? "" : s.substr(i, j - i); }
struct Router { sockaddr_in at{}; string host, control, service; u32 self = 0; };
string http(const sockaddr_in& to, const string& req, u32* self = nullptr) {
  SOCKET s = socket(AF_INET, SOCK_STREAM, 0); if (s == INVALID_SOCKET) return ""; nonblocking(s); connect(s, (const sockaddr*)&to, sizeof to); string r; WSAPOLLFD p{s, POLLWRNORM, 0};
  if (WSAPoll(&p, 1, 3000) == 1 && !(p.revents & (POLLERR | POLLHUP))) {
    if (self) { sockaddr_in a{}; int n = sizeof a; getsockname(s, (sockaddr*)&a, &n); *self = ntohl(a.sin_addr.s_addr); }
    send(s, req.data(), (int)req.size(), 0); char b[4096]; Clock stop = now() + 4000;
    while (now() < stop && r.size() < 1 << 18) { p = {s, POLLRDNORM, 0}; if (WSAPoll(&p, 1, 1000) < 1) continue; int n = recv(s, b, sizeof b, 0); if (n <= 0) break; r.append(b, n);
      size_t h = r.find("\r\n\r\n"); if (h != string::npos) { string low = r.substr(0, h); for (auto& c : low) c = (char)tolower(c); size_t l = low.find("content-length:"); if (l != string::npos && r.size() >= h + 4 + strtoull(low.c_str() + l + 15, nullptr, 10)) break; } }
  }
  closesocket(s); return r;
}
bool find_router(Router& out) {
  std::vector<SOCKET> socks; sockaddr_in to = addr(0xeffffffa, 1900); if (const char* t = test_env("CCR_SSDP")) to = addr(INADDR_LOOPBACK, atoi(t)); else if (loopback_only()) return false;
  for (u32 ip : own_ips()) { SOCKET s = socket(AF_INET, SOCK_DGRAM, 0); sockaddr_in a = addr(ip, 0); if (bind(s, (sockaddr*)&a, sizeof a)) { closesocket(s); continue; } nonblocking(s); socks.push_back(s); }
  bool ok = false; std::set<string> tried;
  for (int round = 0; round < 2 && !ok; round++) {
    for (SOCKET s : socks) for (const char* st : {"urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2"}) {
      string m = string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ") + st + "\r\n\r\n"; sendto(s, m.data(), (int)m.size(), 0, (sockaddr*)&to, sizeof to); }
    for (Clock stop = now() + 1800; now() < stop && !ok;) {
      std::vector<WSAPOLLFD> p; for (SOCKET s : socks) p.push_back({s, POLLRDNORM, 0}); if (p.empty() || WSAPoll(p.data(), (ULONG)p.size(), 300) < 1) { if (p.empty()) break; continue; }
      for (auto& f : p) if (f.revents & POLLRDNORM) {
        char b[2048]; sockaddr_in from{}; int fl = sizeof from, n = recvfrom(f.fd, b, sizeof b, 0, (sockaddr*)&from, &fl); if (n <= 0) continue; string r(b, n), low = r; for (auto& c : low) c = (char)tolower(c);
        size_t l = low.find("location:"); if (l == string::npos) continue; string url = r.substr(l + 9, r.find('\r', l) - l - 9); url.erase(0, url.find_first_not_of(' ')); if (!tried.insert(url).second || url.rfind("http://", 0)) continue;
        Router g; size_t sl = url.find('/', 7); g.host = url.substr(7, sl == string::npos ? sl : sl - 7); string path = sl == string::npos ? "/" : url.substr(sl); size_t co = g.host.find(':'); in_addr ip{};
        if (InetPtonA(AF_INET, g.host.substr(0, co).c_str(), &ip) != 1 || ip.s_addr != from.sin_addr.s_addr) continue;           // only the device that answered
        g.at = addr(ntohl(ip.s_addr), co == string::npos ? 80 : atoi(g.host.c_str() + co + 1)); string d = http(g.at, "GET " + path + " HTTP/1.1\r\nHost: " + g.host + "\r\nConnection: close\r\n\r\n", &g.self);
        for (const char* t : {"urn:schemas-upnp-org:service:WANIPConnection:", "urn:schemas-upnp-org:service:WANPPPConnection:"}) if (size_t i = d.find(t); !ok && i != string::npos) {
          g.service = d.substr(i, strlen(t) + 1); g.control = between(d, "<controlURL>", "</controlURL>", i); if (g.control.rfind("http://", 0) == 0) { size_t q = g.control.find('/', 7); g.control = q == string::npos ? "/" : g.control.substr(q); }
          if (g.control.empty() || g.control.find_first_of("\r\n ") != string::npos) continue; if (g.control[0] != '/') g.control = "/" + g.control; out = g; ok = true; }
      }
    }
  }
  for (SOCKET s : socks) closesocket(s); return ok;
}
string soap(const Router& g, const string& action, const string& args) {
  string body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" + g.service + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>";
  return http(g.at, "POST " + g.control + " HTTP/1.1\r\nHost: " + g.host + "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + g.service + "#" + action + "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
}
bool worked(const string& r) { return r.compare(0, 5, "HTTP/") == 0 && r.size() > 12 && r.compare(9, 3, "200") == 0; }
bool map_port(const Router& g, int port, bool& lasting) {
  in_addr me; me.s_addr = htonl(g.self); char ip[32]; InetNtopA(AF_INET, &me, ip, sizeof ip);
  auto ask = [&](int lease) { return soap(g, "AddPortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) + "</NewExternalPort><NewProtocol>TCP</NewProtocol><NewInternalPort>" + std::to_string(kMpOnlinePort) + "</NewInternalPort><NewInternalClient>" + ip +
    "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>ChuChu Rocket Universe</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(lease) + "</NewLeaseDuration>"); };
  string r = ask(3600); lasting = false; if (!worked(r) && r.find("<errorCode>725<") != string::npos) lasting = true, r = ask(0);     // this router only keeps mappings until they are removed
  if (!worked(r)) rt_log("multiplayer: the router refused the port, error %s", between(r, "<errorCode>", "</errorCode>").c_str()); return worked(r);
}
void unmap_port(const Router& g, int port) { soap(g, "DeletePortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) + "</NewExternalPort><NewProtocol>TCP</NewProtocol>"); }
u32 stun_ip() {                                               // without UPnP, ask a public STUN server (RFC 5389) what address this connection has
  if (loopback_only()) return 0; addrinfo hint{}, *r = nullptr; hint.ai_family = AF_INET; if (getaddrinfo("stun.cloudflare.com", "3478", &hint, &r)) return 0; string id = random_bytes(12), q = string("\0\1\0\0\x21\x12\xa4\x42", 8) + id; u32 ip = 0;
  SOCKET s = socket(AF_INET, SOCK_DGRAM, 0); connect(s, r->ai_addr, (int)r->ai_addrlen); freeaddrinfo(r);
  for (int i = 0; i < 3 && !ip; i++) { send(s, q.data(), (int)q.size(), 0); WSAPOLLFD p{s, POLLRDNORM, 0}; if (WSAPoll(&p, 1, 1000) < 1) continue; u8 b[512]; int n = recv(s, (char*)b, sizeof b, 0);
    if (n < 20 || b[0] != 1 || b[1] != 1 || memcmp(b + 8, id.data(), 12)) continue; for (int o = 20; o + 4 <= n;) { int t = b[o] << 8 | b[o + 1], l = b[o + 2] << 8 | b[o + 3]; if (t == 0x20 && l >= 8 && o + 12 <= n && b[o + 5] == 1) ip = ((u32)b[o + 8] << 24 | b[o + 9] << 16 | b[o + 10] << 8 | b[o + 11]) ^ 0x2112a442; o += 4 + ((l + 3) & ~3); } }
  closesocket(s); return ip;
}
DWORD WINAPI online_thread(void*) {
  Router g; int port = 0; bool mapped = false, lasting = false; Clock renew = 0;
  for (;;) {
    WaitForSingleObject(g_wake_online, mapped ? 60000 : INFINITE); bool want; { std::lock_guard<std::mutex> l(g_sh.mu); want = g_sh.want; }
    auto report = [](MpOnline s, u32 ip = 0, int p = 0) { std::lock_guard<std::mutex> l(g_sh.mu); if (!g_sh.want) return; g_sh.state = s; g_sh.ip = ip; g_sh.port = p; rt_log("multiplayer: online state %d", (int)s); };
    if (!want) { if (mapped) unmap_port(g, port); mapped = false; continue; }
    if (mapped) { if (!lasting && now() > renew) { bool x; renew = now() + 1800000; if (!map_port(g, port, x)) rt_log("multiplayer: could not renew the port"); } continue; }
    { std::lock_guard<std::mutex> l(g_sh.mu); if (g_sh.state != MpOnline::Opening) continue; }
    if (!find_router(g)) { rt_log("multiplayer: no UPnP router answered"); u32 ip = stun_ip(); report(ip ? MpOnline::Manual : MpOnline::Failed, ip, kMpOnlinePort); continue; }
    string e = soap(g, "GetExternalIPAddress", ""); in_addr a{}; InetPtonA(AF_INET, between(e, "<NewExternalIPAddress>", "</NewExternalIPAddress>").c_str(), &a); u32 ip = ntohl(a.s_addr);
    if (shared_ip(ip) && !(ip >> 24 == 127 && loopback_only())) { rt_log("multiplayer: the router has no public address of its own"); report(MpOnline::Blocked); continue; }
    port = kMpOnlinePort; for (int i = 0; i < 3 && !mapped; i++) { if (i) port = 28000 + (int)(random_bytes(1)[0] & 255) * 4 + i; mapped = map_port(g, port, lasting); }
    renew = now() + 1800000; report(mapped ? MpOnline::Ready : MpOnline::Manual, ip, mapped ? port : kMpOnlinePort);
  }
}

// ---------------------------------------------------------------- requests
struct Search { Conn* who; string code, body, id; bool quick; Clock next, until; SOCKET s; bool online = false; Remote remote; }; std::list<Search> g_search;
std::map<string, Remote> g_tunnels;                           // ticket path -> where the lobby is
// The original server's error numbers, and the game's own translated texts for them.
enum class No { Code, Full, Now };                            // wrong code; four players already; under way, unreachable or another version
string refuse(No why) {
  static const struct { int number, text; const char* log; } t[] = {{983172068, 164390303, "Invalid lobby code"}, {-2024000871, 1561264431, "Lobby full"}, {1930544219, 56371560, "Lobby unavailable"}}; auto& e = t[(int)why];
  return encode("LobbyResult", {A({U((u64)(s64)e.number), U(1), S(e.log), V{}, U((u64)(s64)e.text)})});
}
void reply(Conn* c, const string& body, const char* mime = "application/octet-stream") {
  c->out += "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\nContent-Type: " + mime + "\r\nConnection: close\r\n\r\n" + body; c->finish = true; c->until = now() + 5000;
}
string ticket(const std::shared_ptr<Lobby>& r) { string t = hex(random_bytes(12)); g_tickets[t] = {r, now() + 60000}; return t; }
string admit(const std::shared_ptr<Lobby>& r, bool quick) {
  string t = ticket(r), url = "ws://127.0.0.1:" + std::to_string(g_port) + "/battle";                                          // a guest's own game rewrites this address
  return quick ? encode("MatchResult", {V{}, S(t), S(r->code), S(r->code), S(url), S(t)}) : encode("LobbyResult", {V{}, S(url), S(t), S(r->code)});
}
std::shared_ptr<Lobby> make_room(bool quick) { string c; do { c.clear(); for (int i = 0; i < 4; i++) c += "ABCDEFGHJKLMNPQRSTUVWXYZ"[rng()() % 24]; } while (g_rooms.count(c)); host_lan(); return g_rooms[c] = std::make_shared<Lobby>(c, quick); }
bool joinable(const std::shared_ptr<Lobby>& r) { return r->state == Lobby::Open && r->clients.size() < 4; }
std::shared_ptr<Lobby> quick_room() { for (auto& [c, r] : g_rooms) if (r->quick && joinable(r)) return r; return nullptr; }
Conn* dial(const Remote& to, K after, const string& request) {
  auto n = std::make_unique<Conn>(); n->s = socket(AF_INET, SOCK_STREAM, 0); if (n->s == INVALID_SOCKET) return nullptr; nonblocking(n->s); BOOL y = TRUE; setsockopt(n->s, IPPROTO_TCP, TCP_NODELAY, (char*)&y, sizeof y);
  n->k = K::Dial; n->to = to; n->ready = false; n->held = request; n->stream = after == K::Pipe; n->until = now() + 6000; if (connect(n->s, (const sockaddr*)&to.to, sizeof to.to) && WSAGetLastError() != WSAEWOULDBLOCK) { closesocket(n->s); return nullptr; }
  g_conns.push_back(std::move(n)); return g_conns.back().get();
}
void fetch(Conn* c, const Remote& to, const string& kind, const string& body) {
  Conn* u = dial(to, K::Fetch, "POST " + kind + " HTTP/1.1\r\nHost: ccr\r\nX-CCR: " + g_rules.tag + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body); if (!u) return reply(c, refuse(No::Now));
  u->peer = c; c->peer = u; u->kind = kind;
}
void search(Conn* c, const string& code, bool quick, const string& body) {
  c->k = K::Wait; c->until = now() + 20000; Search q{c, code, body, random_bytes(8), quick, 0, now() + (quick ? 900 : 1600), INVALID_SOCKET};
  if (!quick) { std::lock_guard<std::mutex> l(g_sh.mu); auto it = g_sh.invites.find(code); if (it != g_sh.invites.end()) q.online = true, q.remote = it->second, q.until = now() + 700; }   // a guest on the same network needs no internet
  if (test_env("CCR_NO_LAN")) q.until = 0; q.s = socket(AF_INET, SOCK_DGRAM, 0); BOOL y = TRUE; setsockopt(q.s, SOL_SOCKET, SO_BROADCAST, (char*)&y, sizeof y); sockaddr_in a = addr(any_ip(), 0); bind(q.s, (sockaddr*)&a, sizeof a); nonblocking(q.s); g_search.push_back(std::move(q));
}
void request(Conn* c, const string& path, const string& body, const string& tag) {
  if (c->local) {
    if (path == "/") return reply(c, "{\"code\":0,\"server\":\"http://127.0.0.1:" + std::to_string(g_port) + "/\"}", "application/json");
    if (path == "/clientAuth/login") return reply(c, encode("LoginResult", {V{}, S(hex(random_bytes(8)))}));
    if (path == "/matchmaking/cancel") return reply(c, "\x7f");
    if (path == "/gameLobby/create") return reply(c, admit(make_room(false), false));
    if (path == "/matchmaking/match") { if (auto r = quick_room()) return reply(c, admit(r, true)); return search(c, "", true, body); }
  } else if (tag != g_rules.tag) { rt_log("multiplayer: refused a different version"); return reply(c, refuse(No::Now)); }
  if (path == "/matchmaking/match" && !c->internet) { auto r = quick_room(); return reply(c, r ? admit(r, true) : encode("MatchResult", {A({U(1), U(1), S("No game")})})); }
  if (path != "/gameLobby/join") throw Bad{"unknown request"};
  string code = Reader{body}.message("JoinRequest")[1].s; auto it = g_rooms.find(code);
  if (it != g_rooms.end()) return reply(c, joinable(it->second) ? admit(it->second, false) : refuse(it->second->clients.size() >= 4 ? No::Full : No::Now));
  if (!c->local || code.size() != 4 || code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != string::npos) return reply(c, refuse(No::Code)); search(c, code, false, body);
}
void fetched(Conn* u) {                                       // the friend's PC admitted us: send the game there through this one
  size_t h = u->in.find("\r\n\r\n"); Conn* c = u->peer; string out = refuse(No::Now); bool quick = u->kind == "/matchmaking/match";
  try {
    if (h == string::npos) throw Bad{"no answer"}; auto f = Reader{std::string_view(u->in).substr(h + 4)}.message(quick ? "MatchResult" : "LobbyResult"); int url = quick ? 4 : 1;
    if (!f[0].set && f[url].set) { string id = "/remote/" + hex(random_bytes(8)); if (g_tunnels.size() > 32) g_tunnels.clear(); g_tunnels[id] = u->to; f[url] = S("ws://127.0.0.1:" + std::to_string(g_port) + id); rt_log("multiplayer: joining %s", u->to.key.empty() ? "on the local network" : "over the internet"); }
    out = encode(quick ? "MatchResult" : "LobbyResult", f);
  } catch (const Bad& e) { rt_log("multiplayer: the other PC sent a bad answer: %s", e.why); }
  u->peer = nullptr; u->dead = true; if (c) { c->peer = nullptr; reply(c, out); }
}
void websocket(Conn* c, const string& key) {
  c->k = K::Ws; c->until = now() + 20000;
  c->out += "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Protocol: chat\r\nSec-WebSocket-Accept: " + base64(digest(L"SHA1", key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")) + "\r\n\r\n";
}
bool parse_http(Conn* c) {
  size_t e = c->in.find("\r\n\r\n"); if (e == string::npos) { if (c->in.size() > 8192) throw Bad{"oversized request"}; return false; }
  std::map<string, string> h; string head = c->in.substr(0, e), line = head.substr(0, head.find("\r\n")); for (size_t p = head.find("\r\n"); p != string::npos;) { size_t n = head.find("\r\n", p + 2); string l = head.substr(p + 2, n == string::npos ? n : n - p - 2); size_t q = l.find(':'); if (q != string::npos) { string k = l.substr(0, q); for (auto& x : k) x = (char)tolower(x); q = l.find_first_not_of(' ', q + 1); h[k] = q == string::npos ? "" : l.substr(q); } p = n; }
  size_t a = line.find(' '), b = line.find(' ', a + 1); if (b == string::npos) throw Bad{"bad request"}; string method = line.substr(0, a), path = line.substr(a + 1, b - a - 1);
  if (method == "GET" && path == "/battle") { c->in.erase(0, e + 4); websocket(c, h["sec-websocket-key"]); return true; }
  if (method == "GET" && c->local && g_tunnels.count(path)) {
    string req = "GET /battle" + c->in.substr(b); Conn* u = dial(g_tunnels[path], K::Pipe, req); if (!u) throw Bad{"no connection"}; c->in.clear(); c->k = K::Pipe; c->peer = u; u->peer = c; c->until = u->until = now() + 60000; u->until = now() + 6000; return false;
  }
  if (method != "POST") throw Bad{"bad request"}; size_t n = strtoul(h["content-length"].c_str(), nullptr, 10); if (n > 4096) throw Bad{"oversized request"}; if (c->in.size() < e + 4 + n) return false;
  string body = c->in.substr(e + 4, n); c->in.erase(0, e + 4 + n); request(c, path, body, h["x-ccr"]); return false;
}
bool parse_ws(Conn* c) {
  auto& b = c->in; if (b.size() < 2) return false; u8 op = b[0], l = b[1]; if ((op != 130 && op != 136 && op != 137 && op != 138) || !(l & 128)) throw Bad{"unexpected frame"}; size_t n = l & 127, p = 2;
  if (n == 127) throw Bad{"oversized frame"}; if (n == 126) { if (b.size() < 4) return false; n = (u8)b[2] << 8 | (u8)b[3]; p = 4; } if (n > 16384) throw Bad{"oversized frame"}; if (b.size() < p + 4 + n) return false;
  string d = b.substr(p + 4, n); for (size_t i = 0; i < n; i++) d[i] ^= b[p + i % 4]; b.erase(0, p + 4 + n); c->until = now() + 20000;
  if (op == 136) { ws_send(c, d.substr(0, 125), 8); c->finish = true; return false; } if (op == 137) ws_send(c, d.substr(0, 125), 10); if (op != 130) return true;
  Reader r{d}; int id = (int)(u32)r.number(); string name; for (auto& [k, v] : ids()) if (v == id) name = k; if (name.empty()) throw Bad{"unknown message"}; auto f = r.message(name);
  if (c->room) { auto room = c->room; room->receive(c->index, name, std::move(f)); return true; }
  if (name != "LobbyJoin") throw Bad{"expected LobbyJoin"}; auto it = g_tickets.find(f[0].s); if (it == g_tickets.end()) throw Bad{"unknown ticket"}; auto room = it->second.room; g_tickets.erase(it);
  if (room->code != f[2].s || !joinable(room)) throw Bad{"lobby closed"}; if (f[3].a.size() > 8) throw Bad{"oversized player"}; for (auto& x : f[3].a) if (x.s.size() > 64) throw Bad{"oversized player"};
  f[3].set = true; c->index = room->add(f[3], c); c->room = room; return true;
}
void data(Conn* c) {
  while (!c->dead && !c->finish) switch (c->k) {
    case K::Http: if (!parse_http(c)) return; break;
    case K::Ws: if (!parse_ws(c)) return; break;
    case K::Prove: if (c->in.size() < 32) return; { std::lock_guard<std::mutex> l(g_sh.mu); if (g_sh.key.empty() || !same(c->in.substr(0, 32), digest(L"SHA256", "ccr-join" + c->nonce, &g_sh.key))) throw Bad{"wrong key"}; } c->in.erase(0, 32); c->k = K::Http; c->until = now() + 10000; break;
    case K::Challenge: if (c->in.size() < 20) return; if (c->in.compare(0, 4, "CCR1")) throw Bad{"not a game"}; c->out += digest(L"SHA256", "ccr-join" + c->in.substr(4, 16), &c->to.key) + c->held; c->held.clear(); c->in.erase(0, 20); c->ready = true; c->k = c->stream ? K::Pipe : K::Fetch; c->until = now() + (c->stream ? 60000 : 6000); break;
    case K::Fetch: { size_t h = c->in.find("\r\n\r\n"), l = c->in.find("Content-Length: "); if (c->in.size() > 16384) throw Bad{"oversized answer"}; if (h == string::npos || l > h || c->in.size() < h + 4 + strtoul(c->in.c_str() + l + 16, nullptr, 10)) return; fetched(c); return; }
    case K::Pipe: if (c->peer) { (c->peer->ready ? c->peer->out : c->peer->held) += c->in; c->until = c->peer->until = now() + 60000; } c->in.clear(); return;
    default: return;
  }
}
void lost(Conn* c, const char* why) {
  if (c->dead) return; c->dead = true; if (why) rt_log("multiplayer: connection closed: %s", why); Conn* p = c->peer; c->peer = nullptr;
  if (p) { p->peer = nullptr; if (c->k == K::Pipe || c->stream) p->finish = true, p->until = now() + 3000; else if (!c->local) reply(p, refuse(No::Now)); else p->dead = true; }
}
void accept_on(SOCKET l, int kind) {
  sockaddr_in a{}; int n = sizeof a; SOCKET s = accept(l, (sockaddr*)&a, &n); if (s == INVALID_SOCKET) return; u32 ip = ntohl(a.sin_addr.s_addr); size_t guests = 0; for (auto& c : g_conns) guests += !c->local;
  if ((kind && guests >= 40) || (kind == 1 && !private_ip(ip))) { closesocket(s); return; } nonblocking(s); BOOL y = TRUE; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&y, sizeof y);
  auto c = std::make_unique<Conn>(); c->s = s; c->local = !kind; c->internet = kind == 2; c->until = now() + 10000; if (kind == 2) { c->k = K::Prove; c->nonce = random_bytes(16); c->out = "CCR1" + c->nonce; c->until = now() + 5000; } g_conns.push_back(std::move(c));
}
// "CCR?" id(8) tag(9) code(4, or ---- for any quick match)  ->  "CCR!" id(8) port(2)
void answer_search() {
  char b[64]; sockaddr_in a{}; int l = sizeof a, n; while ((n = recvfrom(g_udp, b, sizeof b, 0, (sockaddr*)&a, &l)) > 0 || (n < 0 && WSAGetLastError() == WSAECONNRESET)) {
    l = sizeof a; if (n != 25 || memcmp(b, "CCR?", 4) || g_rules.tag != string(b + 12, 9) || !private_ip(ntohl(a.sin_addr.s_addr))) continue; string code(b + 21, 4); auto it = g_rooms.find(code); bool have = code == "----" ? !!quick_room() : it != g_rooms.end();
    if (!have || g_lan == INVALID_SOCKET) continue; int p = port_of(g_lan); string r = "CCR!" + string(b + 4, 8); r += (char)(p >> 8); r += (char)p; sendto(g_udp, r.data(), (int)r.size(), 0, (sockaddr*)&a, sizeof a); }
}
void run_searches() {
  for (auto it = g_search.begin(); it != g_search.end();) {
    Search& q = *it; bool alive = false; for (auto& c : g_conns) alive |= c.get() == q.who && !c->dead; bool done = !alive; char b[64]; sockaddr_in a{}; int l = sizeof a, n;
    if (alive && now() >= q.next) { q.next = now() + 300; string m = "CCR?" + q.id + g_rules.tag + (q.quick ? "----" : q.code); std::vector<u32> to = {loopback_only() ? INADDR_LOOPBACK : INADDR_BROADCAST}; for (u32 ip : own_ips()) if (!loopback_only()) to.push_back(ip | 255);
      for (u32 ip : to) { sockaddr_in d = addr(ip, kLanPort); sendto(q.s, m.data(), (int)m.size(), 0, (sockaddr*)&d, sizeof d); } }
    while (!done && ((n = recvfrom(q.s, b, sizeof b, 0, (sockaddr*)&a, &l)) > 0 || (n < 0 && WSAGetLastError() == WSAECONNRESET))) { l = sizeof a; if (n != 14 || memcmp(b, "CCR!", 4) || memcmp(b + 4, q.id.data(), 8)) continue; Remote r; r.to = addr(ntohl(a.sin_addr.s_addr), (u8)b[12] << 8 | (u8)b[13]); fetch(q.who, r, q.quick ? "/matchmaking/match" : "/gameLobby/join", q.body); done = true; }
    if (!done && now() >= q.until) { done = true; if (q.online) fetch(q.who, q.remote, "/gameLobby/join", q.body); else reply(q.who, q.quick ? admit(make_room(true), true) : refuse(No::Code)); }
    if (done) { closesocket(q.s); it = g_search.erase(it); } else ++it;
  }
}
void tidy() {
  for (auto it = g_tickets.begin(); it != g_tickets.end();) it = it->second.until < now() ? g_tickets.erase(it) : std::next(it);
  for (auto it = g_rooms.begin(); it != g_rooms.end();) { bool keep = !it->second->clients.empty(); for (auto& [t, k] : g_tickets) keep |= k.room == it->second; it = keep ? std::next(it) : g_rooms.erase(it); }
  bool want; { std::lock_guard<std::mutex> l(g_sh.mu); if (g_rooms.empty() && g_sh.want) g_sh.want = false, g_sh.state = MpOnline::Off, SetEvent(g_wake_online); want = g_sh.want; }
  if (g_rooms.empty()) shut(g_lan), shut(g_udp);
  if (want && g_net == INVALID_SOCKET) { g_net = listen_on(any_ip(), kMpOnlinePort); if (g_net == INVALID_SOCKET) { rt_log("multiplayer: port %d is in use", kMpOnlinePort); std::lock_guard<std::mutex> l(g_sh.mu); g_sh.want = false; g_sh.state = MpOnline::Failed; } }
  if (!want) { shut(g_net); for (auto& c : g_conns) if (c->internet && !c->room) c->dead = true; }
}
void turn() {
  std::vector<WSAPOLLFD> p; std::vector<Conn*> who; auto put = [&](SOCKET s, short e, Conn* c) { if (s != INVALID_SOCKET) p.push_back({s, e, 0}), who.push_back(c); };
  put(g_gate, POLLRDNORM, nullptr); put(g_lan, POLLRDNORM, nullptr); put(g_net, POLLRDNORM, nullptr); put(g_udp, POLLRDNORM, nullptr); for (auto& q : g_search) put(q.s, POLLRDNORM, nullptr);
  for (auto& c : g_conns) { bool full = c->peer && c->peer->out.size() + c->peer->held.size() > 1 << 18; put(c->s, (short)((c->k == K::Dial || !c->out.empty() ? POLLWRNORM : 0) | (c->k == K::Dial || full ? 0 : POLLRDNORM)), c.get()); }
  Clock t = now(), next = t + 250; for (auto& [c, r] : g_rooms) next = std::min(next, r->due()); for (auto& q : g_search) next = std::min(next, std::min(q.next, q.until)); WSAPoll(p.data(), (ULONG)p.size(), next > t ? (int)(next - t) : 0);
  for (size_t i = 0; i < p.size(); i++) {
    if (!p[i].revents) continue; Conn* c = who[i];
    if (!c) { if (p[i].fd == g_gate) accept_on(g_gate, 0); else if (p[i].fd == g_lan) accept_on(g_lan, 1); else if (p[i].fd == g_net) accept_on(g_net, 2); else if (p[i].fd == g_udp) answer_search(); continue; }
    if (c->dead) continue;
    if (c->k == K::Dial) { if (p[i].revents & (POLLERR | POLLHUP)) { lost(c, "the other PC cannot be reached"); continue; } if (c->to.key.empty()) c->out = c->held, c->held.clear(), c->ready = true, c->k = c->stream ? K::Pipe : K::Fetch; else c->k = K::Challenge; c->until = now() + (c->k == K::Pipe ? 60000 : 6000); continue; }
    if (p[i].revents & (POLLRDNORM | POLLHUP | POLLERR)) {
      char b[16384]; int n = recv(c->s, b, sizeof b, 0); if (n > 0) { if (c->finish) continue; c->in.append(b, n); try { data(c); } catch (const Bad& e) { lost(c, e.why); } }
      else if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) lost(c, nullptr); }
  }
  for (auto& [c, r] : std::map(g_rooms)) r->tick(); run_searches();
  for (auto& c : g_conns) {
    if (c->dead) continue; if (!c->out.empty() && c->k != K::Dial) { int n = send(c->s, c->out.data(), (int)std::min<size_t>(c->out.size(), 1 << 16), 0); if (n > 0) c->out.erase(0, n); else if (WSAGetLastError() != WSAEWOULDBLOCK) { lost(c.get(), nullptr); continue; } }
    if (c->finish && c->out.empty()) { shutdown(c->s, SD_SEND); lost(c.get(), nullptr); } else if (now() > c->until) lost(c.get(), "no answer");
  }
  for (bool again = true; again;) { again = false; for (auto& c : g_conns) if (c->dead && c->room) { auto r = std::move(c->room); c->room = nullptr; r->leave(c->index); again = true; } }
  for (auto& c : g_conns) if (c->dead) { if (c->peer) { c->peer->peer = nullptr; c->peer->dead = true; } closesocket(c->s); }
  g_conns.remove_if([](auto& c) { return c->dead; }); tidy();
}
DWORD WINAPI net_thread(void*) { timeBeginPeriod(1); for (;;) { try { turn(); } catch (const Bad& e) { rt_log("multiplayer: %s", e.why); } catch (const std::exception& e) { rt_log("multiplayer: %s", e.what()); } } }

// Invitation: LOBBY-xxxxxx-xxxxxx-xxxxxx-xxxxxx, 15 bytes in base 32: address, port, key, check.
const char* const k32 = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
char check(const string& code, const string& d) { return digest(L"SHA256", code + d)[0]; }
} // namespace

uint16_t mp_start() {
  static bool once; if (once) return g_port; once = true; WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w) || !load_rules()) return 0;
  g_gate = listen_on(INADDR_LOOPBACK, 0); if (g_gate == INVALID_SOCKET) { rt_log("multiplayer: no loopback port, error %d", WSAGetLastError()); return 0; } g_port = (u16)port_of(g_gate);
  g_wake_online = CreateEventW(nullptr, FALSE, FALSE, nullptr); CloseHandle(CreateThread(nullptr, 0, net_thread, nullptr, 0, nullptr)); CloseHandle(CreateThread(nullptr, 0, online_thread, nullptr, 0, nullptr)); return g_port;
}
void mp_online(bool on) { { std::lock_guard<std::mutex> l(g_sh.mu); if (on == g_sh.want) return; g_sh.want = on; g_sh.state = on ? MpOnline::Opening : MpOnline::Off; g_sh.ip = 0; if (on) g_sh.key = random_bytes(8); } SetEvent(g_wake_online); }
MpOnline mp_state() { std::lock_guard<std::mutex> l(g_sh.mu); return g_sh.state; }
std::string mp_invite(const std::string& code) {
  string d; { std::lock_guard<std::mutex> l(g_sh.mu); if (!g_sh.want || !g_sh.ip || code.size() != 4) return ""; for (int s = 24; s >= 0; s -= 8) d += (char)(g_sh.ip >> s); d += (char)(g_sh.port >> 8); d += (char)g_sh.port; d += g_sh.key; } d += check(code, d);
  string r = code; for (int i = 0; i < 24; i++) { if (i % 6 == 0) r += '-'; int bit = i * 5; u32 v = (u8)d[bit / 8] << 8 | (bit / 8 + 1 < 15 ? (u8)d[bit / 8 + 1] : 0); r += k32[v >> (11 - bit % 8) & 31]; } return r;
}
std::string mp_accept(const std::string& text) {
  string plain; auto letter = [](char c) { return c >= 'A' && c <= 'Z'; }; auto word = [](char c) { return isalnum((u8)c) || c == '-'; };
  for (size_t i = 0; i < text.size() && i < 4096;) {
    size_t e = i; while (e < text.size() && word(text[e])) e++; string t = text.substr(i, e - i); i = e + 1; for (auto& c : t) c = (char)toupper((u8)c);
    if (t.size() < 4 || !std::all_of(t.begin(), t.begin() + 4, letter)) continue; if (t.size() == 4) { if (text.substr(e - 4, 4) == t) plain = t; continue; } if (t.size() != 32) continue;
    string d(15, 0); bool ok = true; for (int k = 0, p = 4; k < 24 && ok; k++) { if (k % 6 == 0) ok = t[p++] == '-'; const char* q = ok && t[p] ? strchr(k32, t[p++]) : nullptr; if (!(ok = ok && q)) break; for (int b = 0; b < 5; b++) if ((q - k32) >> (4 - b) & 1) d[(k * 5 + b) / 8] |= (char)(128 >> (k * 5 + b) % 8); }
    string code = t.substr(0, 4), body = d.substr(0, 14); if (!ok || check(code, body) != d[14]) continue; Remote r; r.to = addr((u32)(u8)d[0] << 24 | (u8)d[1] << 16 | (u8)d[2] << 8 | (u8)d[3], (u8)d[4] << 8 | (u8)d[5]); r.key = d.substr(6, 8);
    std::lock_guard<std::mutex> l(g_sh.mu); if (g_sh.invites.size() > 32) g_sh.invites.clear(); g_sh.invites[code] = r; return code;
  }
  return plain;
}
