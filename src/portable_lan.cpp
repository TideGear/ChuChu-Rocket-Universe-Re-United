// Self-contained cross-platform C++20 LAN client for Re-United (tools/lan_protocol.py wire format).
// Zero external dependencies (built-in SHA-1 + Base64, Winsock2 / POSIX sockets).
#include "portable_lan.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
static constexpr sock_t kBadSock = INVALID_SOCKET;
static void close_sock(sock_t s) { if (s != kBadSock) closesocket(s); }
static void set_nonblock(sock_t s, bool nb) { u_long v = nb ? 1 : 0; ioctlsocket(s, FIONBIO, &v); }
static bool wsa_init() { static bool ok = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }(); return ok; }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
static constexpr sock_t kBadSock = -1;
static void close_sock(sock_t s) { if (s >= 0) close(s); }
static void set_nonblock(sock_t s, bool nb) {
    int f = fcntl(s, F_GETFL, 0);
    if (f >= 0) fcntl(s, F_SETFL, nb ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
}
static bool wsa_init() { return true; }
#endif

namespace {
using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s64 = int64_t;
using std::string;

constexpr u32 kPlaceArrow = 0xD09CD371;
constexpr int32_t kMsgLobbyJoin = -48401920;
constexpr int32_t kMsgLobbyDetails = -139057748;
constexpr int32_t kMsgLobbyStartGame = -647134114;
constexpr int32_t kMsgBattleLoad = -248034850;
constexpr int32_t kMsgBattleReady = 906097579;
constexpr int32_t kMsgBattleStart = 907468394;
constexpr int32_t kMsgBattleServerUpdate = 227910372;
constexpr int32_t kMsgBattleClientUpdate = 1179836780;
constexpr int32_t kMsgBattleFinish = 1979757451;
constexpr int32_t kMsgBattleScores = -1948533991;
constexpr int32_t kMsgBattleResult = -1975193835;

// ---------------- minimal SHA-1 & Base64 for RFC 6455 ----------------
inline u32 rol32(u32 v, int n) { return (v << n) | (v >> (32 - n)); }

string sha1(const string& msg) {
    std::vector<u8> data(msg.begin(), msg.end());
    u64 bit_len = u64(data.size()) * 8;
    data.push_back(0x80);
    while ((data.size() % 64) != 56) data.push_back(0);
    for (int i = 7; i >= 0; --i) data.push_back(u8((bit_len >> (i * 8)) & 0xff));

    u32 h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    for (size_t off = 0; off < data.size(); off += 64) {
        u32 w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = (u32(data[off + i * 4]) << 24) | (u32(data[off + i * 4 + 1]) << 16) |
                   (u32(data[off + i * 4 + 2]) << 8) | u32(data[off + i * 4 + 3]);
        for (int i = 16; i < 80; ++i) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        u32 a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            u32 f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else             { f = b ^ c ^ d;            k = 0xCA62C1D6; }
            u32 tmp = rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol32(b, 30); b = a; a = tmp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    string out(20, 0);
    u32 hs[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        out[i * 4 + 0] = char((hs[i] >> 24) & 0xff);
        out[i * 4 + 1] = char((hs[i] >> 16) & 0xff);
        out[i * 4 + 2] = char((hs[i] >> 8) & 0xff);
        out[i * 4 + 3] = char(hs[i] & 0xff);
    }
    return out;
}

string base64_enc(const string& s) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    string r;
    for (size_t i = 0; i < s.size(); i += 3) {
        u32 v = (u32(u8(s[i])) << 16) |
                (i + 1 < s.size() ? u32(u8(s[i + 1])) << 8 : 0) |
                (i + 2 < s.size() ? u32(u8(s[i + 2])) : 0);
        for (int j = 0; j < 4; ++j)
            r += (i + size_t(j) > s.size()) ? '=' : t[(v >> (18 - 6 * j)) & 63];
    }
    return r;
}

// ---------------- NetworkBuffer wire format ----------------
struct V { bool set = false; u64 n = 0; string s; std::vector<V> a; };
V U(u64 n) { V v; v.set = true; v.n = n; return v; }
V S(string s) { V v; v.set = true; v.s = std::move(s); return v; }
V A(std::vector<V> a) { V v; v.set = true; v.a = std::move(a); return v; }

const std::vector<string>& schema(const string& name) {
    static const std::map<string, std::vector<string>> m = {
        {"JoinRequest", {"*Ping", "s"}},
        {"Ping", {"s", "u"}},
        {"Error", {"z", "u", "s", "s", "z"}},
        {"LobbyResult", {"Error", "s", "s", "s"}},
        {"LobbyJoin", {"s", "DevJoin", "s", "*s"}},
        {"DevJoin", {"s", "s"}},
        {"LobbyDetails", {"s", "Settings", "*Player", "*Team", "u", "u"}},
        {"Settings", {"u", "u", "b"}},
        {"Player", {"u", "s", "u", "b", "*s", "b"}},
        {"Team", {"u", "*u", "u"}},
        {"LobbyStartGame", {}},
        {"BattleLoad", {"s"}},
        {"BattleReady", {}},
        {"BattleStart", {"u", "u", "u", "u"}},
        {"BattleServerUpdate", {"u", "*Command", "u", "*Bonus", "*u"}},
        {"BattleClientUpdate", {"u", "*Command", "*Activate"}},
        {"Command", {"u", "u", "u", "u", "u", "u"}},
        {"Activate", {"u", "*Score", "u"}},
        {"Bonus", {"u", "u", "u", "u", "u", "b", "u"}},
        {"BattleFinish", {}},
        {"BattleScores", {"*Score"}},
        {"Score", {"u", "u"}},
        {"BattleResult", {"*Score", "*Score", "b"}},
    };
    return m.at(name);
}

string varint(u64 n) {
    string r;
    for (; n >= 128; n >>= 7) r += char(128 | (n & 127));
    r += char(n);
    return r;
}

string encode_msg(const string& name, const std::vector<V>& f);
string enc_val(const string& k, const V& v, bool element) {
    if (k == "u") return varint(v.n);
    if (k == "z") return varint((v.n << 1) ^ u64(s64(v.n) >> 63));
    if (k == "b") return "";
    if (k == "s") return varint(v.s.size() + 1) + v.s;
    if (k[0] == '*') {
        string r = varint(v.a.size()), sub = k.substr(1);
        for (const auto& e : v.a) r += enc_val(sub, e, true);
        return r;
    }
    string d = encode_msg(k, v.a);
    return varint(d.size() + (element ? 1 : 0)) + d;
}

string encode_msg(const string& name, const std::vector<V>& f) {
    const auto& k = schema(name);
    string r;
    for (size_t i = 0; i < f.size() && i < k.size(); ++i)
        if (f[i].set) r += varint(i) + enc_val(k[i], f[i], false);
    return r;
}

string packet(int32_t msg_id, const string& name, const std::vector<V>& f) {
    return varint(u32(msg_id)) + encode_msg(name, f);
}

struct Reader {
    std::string_view d;
    size_t p = 0;
    bool ok = true;

    std::string_view take(u64 n) {
        if (!ok || n > d.size() - p) { ok = false; return {}; }
        auto out = d.substr(p, size_t(n));
        p += size_t(n);
        return out;
    }
    u64 num() {
        u64 n = 0;
        for (int s = 0; s < 64; s += 7) {
            auto t = take(1);
            if (!ok) return 0;
            u8 x = u8(t[0]);
            n |= u64(x & 127) << s;
            if (x < 128) return n;
        }
        ok = false;
        return 0;
    }
    V val(const string& k, bool element = false) {
        V v;
        v.set = true;
        if (k == "u") v.n = num();
        else if (k == "z") { u64 n = num(); v.n = (n >> 1) ^ (-(n & 1)); }
        else if (k == "b") {}
        else if (k == "s") {
            u64 n = num();
            if (!ok) return v;
            if (n) v.s = string(take(n - 1));
            else v.set = false;
        } else if (k[0] == '*') {
            u64 n = num();
            if (!ok || n > 1024) { ok = false; return v; }
            string sub = k.substr(1);
            while (n-- && ok) v.a.push_back(val(sub, true));
        } else {
            u64 n = num();
            if (!ok) return v;
            if (element && !n--) { ok = false; return v; }
            auto slice = take(n);
            if (!ok) return v;
            Reader sub{slice};
            v.a = sub.msg(k);
            if (!sub.ok) ok = false;
        }
        return v;
    }
    std::vector<V> msg(const string& name) {
        const auto& k = schema(name);
        std::vector<V> f(k.size());
        while (ok && p < d.size()) {
            u64 i = num();
            if (!ok || i >= k.size()) { ok = false; return f; }
            f[size_t(i)] = val(k[size_t(i)]);
        }
        return f;
    }
};

sock_t tcp_connect(const char* host, uint16_t port) {
    if (!wsa_init() || !host) return kBadSock;
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char pstr[16];
    snprintf(pstr, sizeof pstr, "%u", unsigned(port));
    if (getaddrinfo(host, pstr, &hints, &res) != 0 || !res) return kBadSock;
    sock_t s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == kBadSock || connect(s, res->ai_addr, int(res->ai_addrlen)) != 0) {
        close_sock(s);
        freeaddrinfo(res);
        return kBadSock;
    }
    freeaddrinfo(res);
    return s;
}

bool send_all(sock_t s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = int(send(s, data + sent, int(len - sent), 0));
        if (n <= 0) return false;
        sent += size_t(n);
    }
    return true;
}

string http_post(const char* host, uint16_t port, const string& path, const string& body) {
    sock_t s = tcp_connect(host, port);
    if (s == kBadSock) return {};
    string req = "POST " + path + " HTTP/1.1\r\nHost: " + string(host) + ":" + std::to_string(port) +
                 "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    if (!send_all(s, req.data(), req.size())) { close_sock(s); return {}; }
    string resp;
    char buf[4096];
    for (;;) {
        int n = int(recv(s, buf, sizeof buf, 0));
        if (n <= 0) break;
        resp.append(buf, size_t(n));
        if (resp.size() > 65536) break;
    }
    close_sock(s);
    size_t h = resp.find("\r\n\r\n");
    return h == string::npos ? string{} : resp.substr(h + 4);
}

void set_text(char out[64], const string& s) {
    size_t n = std::min<size_t>(63, s.size());
    std::memcpy(out, s.data(), n);
    out[n] = '\0';
}

bool parse_ws_url(const string& url, string& host, uint16_t& port, string& path) {
    if (url.rfind("ws://", 0) != 0) return false;
    string rest = url.substr(5);
    size_t sl = rest.find('/');
    string hp = sl == string::npos ? rest : rest.substr(0, sl);
    path = sl == string::npos ? "/battle" : rest.substr(sl);
    size_t co = hp.find(':');
    host = co == string::npos ? hp : hp.substr(0, co);
    port = co == string::npos ? 80 : uint16_t(std::atoi(hp.c_str() + co + 1));
    return !host.empty() && port > 0;
}
} // namespace

struct CcrLan {
    sock_t s = kBadSock;
    string rx, tx;
    string code;
    int32_t player_index = -1;
    int32_t last_frame = 0;
    bool in_battle = false;
    std::deque<CcrLanEvent> events;
    std::vector<V> pending_cmds;
    std::mt19937 rng{0xC0C0A1B2u};

    void push_err(const string& msg) {
        CcrLanEvent e{};
        e.kind = 7;
        set_text(e.text, msg);
        events.push_back(e);
    }
    void close_ws() {
        close_sock(s);
        s = kBadSock;
        rx.clear();
        tx.clear();
        in_battle = false;
        pending_cmds.clear();
    }
    void queue_frame(const string& payload, u8 op = 2) {
        if (s == kBadSock) return;
        string frame;
        frame += char(0x80 | op);
        size_t n = payload.size();
        if (n < 126) frame += char(0x80 | n);
        else if (n < 65536) { frame += char(0x80 | 126); frame += char((n >> 8) & 0xff); frame += char(n & 0xff); }
        else return;
        u8 mask[4];
        u32 r = rng();
        std::memcpy(mask, &r, 4);
        frame.append(reinterpret_cast<const char*>(mask), 4);
        for (size_t i = 0; i < n; ++i) frame += char(payload[i] ^ mask[i & 3]);
        tx += frame;
    }
    void flush_tx() {
        while (s != kBadSock && !tx.empty()) {
            int n = int(send(s, tx.data(), int(tx.size()), 0));
            if (n > 0) tx.erase(0, size_t(n));
            else break;
        }
    }
    bool open_ws(const string& resp_bytes) {
        close_ws();
        Reader r{resp_bytes};
        auto f = r.msg("LobbyResult");
        if (!r.ok || f.size() < 4) { push_err("bad LobbyResult"); return false; }
        if (f[0].set) { push_err(f[0].a.size() > 2 ? f[0].a[2].s : "lobby refused"); return false; }
        string url = f[1].s, token = f[2].s;
        code = f[3].s;
        string host, path;
        uint16_t port = 0;
        if (!parse_ws_url(url, host, port, path)) { push_err("bad ws url"); return false; }
        s = tcp_connect(host.c_str(), port);
        if (s == kBadSock) { push_err("ws connect failed"); return false; }
        string key_raw(16, 0);
        for (int i = 0; i < 16; ++i) key_raw[size_t(i)] = char(rng() & 0xff);
        string key = base64_enc(key_raw);
        string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
                     "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Protocol: chat\r\n"
                     "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key + "\r\n\r\n";
        if (!send_all(s, req.data(), req.size())) { close_ws(); push_err("ws send failed"); return false; }
        string hdr;
        char ch;
        while (hdr.find("\r\n\r\n") == string::npos && hdr.size() < 4096) {
            int n = int(recv(s, &ch, 1, 0));
            if (n <= 0) { close_ws(); push_err("ws handshake failed"); return false; }
            hdr += ch;
        }
        string expect = base64_enc(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
        if (hdr.find(expect) == string::npos) { close_ws(); push_err("bad ws accept"); return false; }
        set_nonblock(s, true);
        queue_frame(packet(kMsgLobbyJoin, "LobbyJoin", {S(token), V{}, S(code), A({S("portable")})}));
        flush_tx();
        return true;
    }
    void handle_packet(const string& payload) {
        Reader r{payload};
        int32_t id = int32_t(u32(r.num()));
        if (!r.ok) return;
        if (id == kMsgLobbyDetails) {
            auto f = r.msg("LobbyDetails");
            if (r.ok && f.size() >= 6) {
                code = f[0].s;
                player_index = int32_t(f[5].n);
                CcrLanEvent e{};
                e.kind = 1;
                e.player_index = player_index;
                set_text(e.text, code);
                events.push_back(e);
            }
        } else if (id == kMsgBattleLoad) {
            auto f = r.msg("BattleLoad");
            if (r.ok && !f.empty()) {
                CcrLanEvent e{};
                e.kind = 2;
                set_text(e.text, f[0].s);
                events.push_back(e);
            }
        } else if (id == kMsgBattleStart) {
            in_battle = true;
            last_frame = 0;
            pending_cmds.clear();
            CcrLanEvent e{};
            e.kind = 3;
            events.push_back(e);
        } else if (id == kMsgBattleServerUpdate) {
            auto f = r.msg("BattleServerUpdate");
            if (!r.ok || f.size() < 2) return;
            last_frame = int32_t(f[0].n);
            for (const auto& cmd : f[1].a) {
                if (cmd.a.size() >= 5) {
                    CcrLanEvent e{};
                    e.kind = 4;
                    e.player_index = int32_t(cmd.a[0].n);
                    e.frame = int32_t(cmd.a[1].n);
                    e.node_id = int32_t(cmd.a[3].n);
                    e.exit_dir = int32_t(cmd.a[4].n);
                    events.push_back(e);
                }
            }
            if (in_battle) {
                std::vector<V> out_cmds = std::move(pending_cmds);
                pending_cmds.clear();
                for (auto& c : out_cmds) c.a[1] = U(u64(last_frame + 1));
                queue_frame(packet(kMsgBattleClientUpdate, "BattleClientUpdate", {U(u64(last_frame)), A(out_cmds), A({})}));
                flush_tx();
            }
        } else if (id == kMsgBattleFinish) {
            in_battle = false;
            CcrLanEvent e{};
            e.kind = 5;
            e.frame = last_frame;
            events.push_back(e);
        } else if (id == kMsgBattleResult) {
            auto f = r.msg("BattleResult");
            if (r.ok && f.size() >= 3) {
                CcrLanEvent e{};
                e.kind = 6;
                e.param = f[2].set ? 1 : 0;
                events.push_back(e);
            }
        }
    }
};

CCR_LAN_API CcrLan* ccr_lan_create() { return new CcrLan(); }
CCR_LAN_API void ccr_lan_destroy(CcrLan* lan) { if (lan) { lan->close_ws(); delete lan; } }

CCR_LAN_API bool ccr_lan_create_lobby(CcrLan* lan, const char* host, uint16_t port) {
    if (!lan || !host) return false;
    string body = http_post(host, port, "/gameLobby/create", "");
    return !body.empty() && lan->open_ws(body);
}

CCR_LAN_API bool ccr_lan_join_lobby(CcrLan* lan, const char* host, uint16_t port, const char* code) {
    if (!lan || !host || !code) return false;
    string req = encode_msg("JoinRequest", {A({}), S(code)});
    string body = http_post(host, port, "/gameLobby/join", req);
    return !body.empty() && lan->open_ws(body);
}

CCR_LAN_API bool ccr_lan_start_game(CcrLan* lan) {
    if (!lan || lan->s == kBadSock) return false;
    lan->queue_frame(packet(kMsgLobbyStartGame, "LobbyStartGame", {}));
    lan->flush_tx();
    return true;
}

CCR_LAN_API bool ccr_lan_send_ready(CcrLan* lan) {
    if (!lan || lan->s == kBadSock) return false;
    lan->queue_frame(packet(kMsgBattleReady, "BattleReady", {}));
    lan->flush_tx();
    return true;
}

CCR_LAN_API bool ccr_lan_send_arrow(CcrLan* lan, int32_t node_id, int32_t exit_dir) {
    if (!lan || lan->s == kBadSock || lan->player_index < 0 || node_id < 0 || node_id >= 65536 || exit_dir < 0 || exit_dir >= 4)
        return false;
    lan->pending_cmds.push_back(A({U(u64(lan->player_index)), U(u64(lan->last_frame + 1)), U(kPlaceArrow), U(u64(node_id)), U(u64(exit_dir)), U(0)}));
    return true;
}

CCR_LAN_API bool ccr_lan_send_scores(CcrLan* lan, const int32_t* teams, const int32_t* scores, uint32_t count) {
    if (!lan || lan->s == kBadSock || !teams || !scores || count == 0 || count > 4) return false;
    std::vector<V> list;
    for (uint32_t i = 0; i < count; ++i) list.push_back(A({U(u64(teams[i])), U(u64(std::max(0, scores[i])))}));
    lan->queue_frame(packet(kMsgBattleScores, "BattleScores", {A(list)}));
    lan->flush_tx();
    return true;
}

CCR_LAN_API bool ccr_lan_poll(CcrLan* lan, CcrLanEvent* out_event) {
    if (!lan || !out_event) return false;
    if (lan->s != kBadSock) {
        lan->flush_tx();
        char buf[8192];
        for (;;) {
            int n = int(recv(lan->s, buf, sizeof buf, 0));
            if (n > 0) lan->rx.append(buf, size_t(n));
            else break;
        }
        while (lan->rx.size() >= 2) {
            u8 op = u8(lan->rx[0]) & 0x0f;
            bool masked = (u8(lan->rx[1]) & 0x80) != 0;
            size_t len = u8(lan->rx[1]) & 0x7f;
            size_t pos = 2;
            if (len == 126) {
                if (lan->rx.size() < 4) break;
                len = (size_t(u8(lan->rx[2])) << 8) | size_t(u8(lan->rx[3]));
                pos = 4;
            } else if (len == 127) {
                lan->push_err("oversized ws frame");
                lan->close_ws();
                break;
            }
            size_t moff = pos;
            if (masked) pos += 4;
            if (lan->rx.size() < pos + len) break;
            string payload = lan->rx.substr(pos, len);
            if (masked) {
                for (size_t i = 0; i < len; ++i) payload[i] ^= lan->rx[moff + (i & 3)];
            }
            lan->rx.erase(0, pos + len);
            if (op == 2) lan->handle_packet(payload);
            else if (op == 9) { lan->queue_frame(payload.substr(0, 125), 10); lan->flush_tx(); }
            else if (op == 8) { lan->close_ws(); break; }
        }
    }
    if (lan->events.empty()) {
        *out_event = {};
        return false;
    }
    *out_event = lan->events.front();
    lan->events.pop_front();
    return true;
}
