// BSD sockets for the recompiled game on Winsock (Darwin constants, structures and errno values), and the bridge to the engine's TLS library.
#include "rt.h"
#include "multiplayer.h"
#include <ws2tcpip.h>
#include <algorithm>
#include <mutex>
#include <vector>
#include <string_view>

// Change just the gatekeeper URL in the private mapping of global-metadata.dat (IL2CPP v24 or v27, whose literal tables are alike), before any literal is interned. Never edit the file.
// It normally leads to multiplayer.cpp in this process. CCR_LAN names the address of a separate tools/lan_server.py, used by the cut-level previews.
static const std::string& localHost() {
  static const std::string host = [] {
    const char* value = getenv("CCR_LAN"); in_addr ip{}; if (value && InetPtonA(AF_INET, value, &ip) == 1) return std::string(value) + ":27890";
    int port = mp_start(); return port ? "127.0.0.1:" + std::to_string(port) : std::string();
  }();
  return host;
}
void net_local_metadata(char* data, size_t size) {
  auto* header = (u32*)data;
  if (size < 24 || header[0] != 0xfab11baf || (header[1] != 24 && header[1] != 27) || localHost().empty()) return;
  size_t table = header[2], bytes = header[3], strings = header[4], length = header[5];
  if (table < 24 || table % 4 || bytes % 8 || table + bytes > strings || strings + length > size) return;
  constexpr std::string_view gate = "https://gatekeeper.hardlightgames.com";
  std::string url = "http://" + localHost();
  for (size_t pos = table; pos + 8 <= table + bytes; pos += 8) {
    auto* entry = (u32*)(data + pos);
    if (entry[0] != gate.size() || entry[1] + gate.size() > length) continue;
    char* text = data + strings + entry[1];
    if (std::string_view(text, gate.size()) != gate || url.size() > gate.size()) continue;
    memcpy(text, url.data(), url.size());
    entry[0] = (u32)url.size();
    rt_log("Local multiplayer at %s", url.c_str());
    return;
  }
}

// ---------------------------------------------------------------- errors
static int werrno(int e) {  // Winsock error -> Darwin errno
  switch (e) {
    case 0: return 0; case WSAEINTR: return 4; case WSAEBADF: case WSAENOTSOCK: return 9; case WSAEACCES: return 13; case WSAEFAULT: return 14; case WSAEINVAL: return 22; case WSAEMFILE: return 24;
    case WSAEWOULDBLOCK: return 35; case WSAEINPROGRESS: return 36; case WSAEALREADY: return 37; case WSAEDESTADDRREQ: return 39; case WSAEMSGSIZE: return 40; case WSAEPROTOTYPE: return 41; case WSAENOPROTOOPT: return 42;
    case WSAEPROTONOSUPPORT: return 43; case WSAESOCKTNOSUPPORT: return 44; case WSAEOPNOTSUPP: return 45; case WSAEPFNOSUPPORT: return 46; case WSAEAFNOSUPPORT: return 47; case WSAEADDRINUSE: return 48; case WSAEADDRNOTAVAIL: return 49;
    case WSAENETDOWN: return 50; case WSAENETUNREACH: return 51; case WSAENETRESET: return 52; case WSAECONNABORTED: return 53; case WSAECONNRESET: return 54; case WSAENOBUFS: return 55; case WSAEISCONN: return 56; case WSAENOTCONN: return 57;
    case WSAESHUTDOWN: return 58; case WSAETIMEDOUT: return 60; case WSAECONNREFUSED: return 61; case WSAEHOSTDOWN: return 64; case WSAEHOSTUNREACH: return 65; case WSANOTINITIALISED: return 50; default: return 5;
  }
}
static int bad(int e) { return rt_fail(e); }
static int sockerr() { return bad(werrno(WSAGetLastError())); }
static void start() { static bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }(); (void)ok; }

// ---------------------------------------------------------------- descriptors: sockets get numbers from NET_BASE up, so they never meet a C runtime file number
struct Sk { SOCKET s; bool nb, used; };
static std::mutex g_mx; static std::vector<Sk> g_sk; static size_t g_next;
static int add(SOCKET s) {
  std::lock_guard<std::mutex> l(g_mx); if (g_sk.empty()) g_sk.resize(NET_MAX);
  for (size_t k = 0; k < NET_MAX; k++) { size_t i = (g_next + k) % NET_MAX; if (!g_sk[i].used) { g_sk[i] = {s, false, true}; g_next = i + 1; return NET_BASE + (int)i; } }
  closesocket(s); return bad(24);
}
static SOCKET get(int fd) { std::lock_guard<std::mutex> l(g_mx); size_t i = (size_t)(fd - NET_BASE); return fd >= NET_BASE && i < g_sk.size() && g_sk[i].used ? g_sk[i].s : INVALID_SOCKET; }
#define SK SOCKET s = get(fd); if (s == INVALID_SOCKET) return bad(9)
int net_close(int fd) { SOCKET s; { std::lock_guard<std::mutex> l(g_mx); size_t i = (size_t)(fd - NET_BASE); if (i >= g_sk.size() || !g_sk[i].used) return bad(9); s = g_sk[i].s; g_sk[i].used = false; } return closesocket(s) ? sockerr() : 0; }
static int clampn(size_t n) { return (int)std::min<size_t>(n, 1 << 30); }
i64 net_read(int fd, void* b, size_t n) { SK; int r = recv(s, (char*)b, clampn(n), 0); return r < 0 ? sockerr() : r; }
i64 net_write(int fd, const void* b, size_t n) { SK; int r = send(s, (const char*)b, clampn(n), 0); return r < 0 ? sockerr() : r; }
int net_fcntl(int fd, int cmd, i64 arg) {
  SK; if (cmd == 3) { std::lock_guard<std::mutex> l(g_mx); return 2 | (g_sk[fd - NET_BASE].nb ? 4 : 0); }                 // F_GETFL: O_RDWR, O_NONBLOCK
  if (cmd == 4) { u_long nb = (arg & 4) != 0; if (ioctlsocket(s, FIONBIO, &nb)) return sockerr(); std::lock_guard<std::mutex> l(g_mx); g_sk[fd - NET_BASE].nb = nb; }  // F_SETFL
  return 0;
}
int net_ioctl(int fd, u64 rq, void* p) {
  SK; if ((u32)rq == 0x4004667f) { u_long n = 0; if (ioctlsocket(s, FIONREAD, &n)) return sockerr(); *(int*)p = (int)n; return 0; }
  if ((u32)rq == 0x8004667e) return net_fcntl(fd, 4, *(int*)p ? 4 : 0);
  return bad(25);
}
// The game polls its wake-up pipe together with sockets, so the pipe is a connected loopback pair. p[0] is the read end.
int net_pipe(int* p) {
  start(); SOCKET l = socket(AF_INET, SOCK_STREAM, 0), a = INVALID_SOCKET, b = INVALID_SOCKET; sockaddr_in ad{}, me{}, peer{}; ad.sin_family = AF_INET; ad.sin_addr.s_addr = htonl(INADDR_LOOPBACK); int n = sizeof ad;
  bool ok = l != INVALID_SOCKET && !bind(l, (sockaddr*)&ad, n) && !getsockname(l, (sockaddr*)&ad, &n) && !listen(l, 1) && (b = socket(AF_INET, SOCK_STREAM, 0)) != INVALID_SOCKET && !connect(b, (sockaddr*)&ad, n);
  int m = sizeof me, q = sizeof peer; ok = ok && (a = accept(l, (sockaddr*)&peer, &q)) != INVALID_SOCKET && !getsockname(b, (sockaddr*)&me, &m) && me.sin_port == peer.sin_port;  // the peer is our own socket
  int e = ok ? 0 : werrno(WSAGetLastError()); if (l != INVALID_SOCKET) closesocket(l);
  if (!ok) { if (a != INVALID_SOCKET) closesocket(a); if (b != INVALID_SOCKET) closesocket(b); return bad(e ? e : 53); }
  BOOL one = 1; setsockopt(b, IPPROTO_TCP, TCP_NODELAY, (char*)&one, sizeof one); p[0] = add(a); p[1] = add(b); return p[0] < 0 || p[1] < 0 ? -1 : 0;
}

// ---------------------------------------------------------------- addresses: Darwin starts with a length byte and a family byte, and AF_INET6 is 30
static int famw(int f) { return f == 30 ? AF_INET6 : f; } static int famd(int f) { return f == AF_INET6 ? 30 : f; }
static bool toW(const void* a, u32 n, sockaddr_storage* o) { if (!a || n < 2 || n > sizeof *o) return false; memset(o, 0, sizeof *o); memcpy(o, a, n); o->ss_family = famw(((const u8*)a)[1]); return true; }
static void toD(const sockaddr_storage* w, int n, void* a, u32* cap) { if (!a || !cap) return; u8 t[sizeof *w]; memcpy(t, w, sizeof t); t[0] = (u8)n; t[1] = (u8)famd(w->ss_family); memcpy(a, t, std::min<u32>(*cap, n)); *cap = n; }

static SV int s_socket(int f, int t, int p) { start(); SOCKET s = socket(famw(f), t, p); return s == INVALID_SOCKET ? sockerr() : add(s); }
static SV int s_connect(int fd, const void* a, u32 n) {
  SK; sockaddr_storage w; if (!toW(a, n, &w)) return bad(22); if (!connect(s, (sockaddr*)&w, n)) return 0;
  int e = WSAGetLastError(); return bad(e == WSAEWOULDBLOCK ? 36 : e == WSAEINVAL ? 37 : werrno(e));   // Darwin says EINPROGRESS, then EALREADY
}
static SV int s_accept(int fd, void* a, u32* n) { SK; sockaddr_storage w; int m = sizeof w; SOCKET c = accept(s, (sockaddr*)&w, &m); if (c == INVALID_SOCKET) return sockerr(); u_long nb = 0; ioctlsocket(c, FIONBIO, &nb); toD(&w, m, a, n); return add(c); }
static SV int s_shutdown(int fd, int how) { SK; return shutdown(s, how) ? sockerr() : 0; }
static SV i64 s_send(int fd, const void* b, size_t n, int fl) { SK; int r = send(s, (const char*)b, clampn(n), fl & 7); return r < 0 ? sockerr() : r; }
static SV i64 s_recvfrom(int fd, void* b, size_t n, int fl, void* a, u32* an) {
  SK; sockaddr_storage w{}; int m = sizeof w; int r = recvfrom(s, (char*)b, clampn(n), fl & 7, a ? (sockaddr*)&w : nullptr, a ? &m : nullptr); if (r < 0) return sockerr();
  if (a) { if (w.ss_family) toD(&w, m, a, an); else if (an) *an = 0; } return r;
}
struct DIov { void* p; size_t n; }; struct DMsg { void* name; u32 namelen; DIov* iov; int iovlen; void* ctl; u32 ctllen; int flags; }; static_assert(sizeof(DMsg) == 48);
static std::vector<WSABUF> bufs(const DMsg* m) { std::vector<WSABUF> v(m->iovlen); for (int i = 0; i < m->iovlen; i++) v[i] = {(ULONG)clampn(m->iov[i].n), (char*)m->iov[i].p}; return v; }
static SV i64 s_sendmsg(int fd, const DMsg* m, int fl) { SK; auto v = bufs(m); sockaddr_storage w; bool to = toW(m->name, m->namelen, &w); DWORD k = 0; return WSASendTo(s, v.data(), v.size(), &k, fl & 7, to ? (sockaddr*)&w : nullptr, to ? m->namelen : 0, nullptr, nullptr) ? sockerr() : (i64)k; }
static SV i64 s_recvmsg(int fd, DMsg* m, int fl) { SK; auto v = bufs(m); DWORD k = 0, f = fl & 7; if (WSARecv(s, v.data(), v.size(), &k, &f, nullptr, nullptr)) return sockerr(); m->flags = 0; m->ctllen = 0; m->namelen = 0; return k; }

// ---------------------------------------------------------------- options: SOL_SOCKET numbers are the same as in Winsock, some value layouts are not
struct DTv { i64 s; int us, pad; }; struct DLinger { int on, sec; };
static SV int s_setsockopt(int fd, int lv, int o, const void* v, u32 n) {
  SK; if (lv == 0xffff) {
    if (o == 0x1022 || o == 0x200 || o == 4) return 0;   // SO_NOSIGPIPE, SO_REUSEPORT: no equivalent. SO_REUSEADDR: the Windows option would let two programs share a port
    if ((o == 0x1005 || o == 0x1006) && n >= 12) { auto* t = (const DTv*)v; DWORD ms = t->s * 1000 + t->us / 1000; if (!ms && t->us) ms = 1; return setsockopt(s, lv, o, (char*)&ms, 4) ? sockerr() : 0; }
    if ((o == 0x80 || o == 0x1080) && n >= 8) { auto* d = (const DLinger*)v; linger l{(u_short)d->on, (u_short)d->sec}; return setsockopt(s, lv, 0x80, (char*)&l, sizeof l) ? sockerr() : 0; }
  }
  return setsockopt(s, lv, o, (const char*)v, n) ? sockerr() : 0;
}
static SV int s_getsockopt(int fd, int lv, int o, void* v, u32* n) {
  SK; if (lv == 0xffff) {
    if (o == 0x1007) { int e = 0, k = 4; if (getsockopt(s, lv, o, (char*)&e, &k)) return sockerr(); *(int*)v = werrno(e); *n = 4; return 0; }
    if (o == 0x1022 || o == 0x200 || o == 4) { *(int*)v = o == 0x1022; *n = 4; return 0; }
    if (o == 0x1020) { u_long k = 0; if (ioctlsocket(s, FIONREAD, &k)) return sockerr(); *(int*)v = (int)k; *n = 4; return 0; }   // SO_NREAD
    if ((o == 0x1005 || o == 0x1006) && *n >= 12) { DWORD ms = 0; int k = 4; if (getsockopt(s, lv, o, (char*)&ms, &k)) return sockerr(); DTv t{ms / 1000, (int)(ms % 1000 * 1000), 0}; *n = std::min<u32>(*n, 16); memcpy(v, &t, *n); return 0; }
    if ((o == 0x80 || o == 0x1080) && *n >= 8) { linger l{}; int k = sizeof l; if (getsockopt(s, lv, 0x80, (char*)&l, &k)) return sockerr(); *(DLinger*)v = {l.l_onoff, l.l_linger}; *n = 8; return 0; }
  }
  int k = *n; if (k >= 4) memset(v, 0, 4); if (getsockopt(s, lv, o, (char*)v, &k)) return sockerr(); *n = k < 4 && *n >= 4 ? 4 : k; return 0;   // Winsock returns one byte for booleans
}

// ---------------------------------------------------------------- waiting
struct DPoll { int fd; short ev, rev; };
static SV int s_poll(DPoll* p, u32 n, int ms) {
  start(); std::vector<WSAPOLLFD> w; std::vector<u32> ix; int done = 0;
  for (u32 i = 0; i < n; i++) {
    p[i].rev = 0; if (p[i].fd < 0) continue; SOCKET s = get(p[i].fd); if (s == INVALID_SOCKET) { p[i].rev = 0x20; done++; continue; }
    short e = 0; if (p[i].ev & 0x41) e |= POLLRDNORM; if (p[i].ev & 0x80) e |= POLLRDBAND; if (p[i].ev & 4) e |= POLLWRNORM; w.push_back({s, e, 0}); ix.push_back(i);
  }
  if (w.empty()) { if (!done && ms) Sleep(ms < 0 ? INFINITE : ms); return done; }
  int r = WSAPoll(w.data(), w.size(), done ? 0 : ms); if (r < 0) return sockerr();
  for (size_t k = 0; k < w.size(); k++) { short e = w[k].revents, o = 0; DPoll& d = p[ix[k]]; if (e & POLLRDNORM) o |= d.ev & 0x41; if (e & POLLRDBAND) o |= d.ev & 0x80; if (e & POLLWRNORM) o |= 4; if (e & POLLERR) o |= 8; if (e & POLLHUP) o |= 0x10; if (e & POLLNVAL) o |= 0x20; d.rev = o; if (o) done++; }
  return done;
}
static SV int s_select(int, void*, void*, void*, void*) { return 0; }   // the game only selects on the console's input, which a windowed program does not have

// ---------------------------------------------------------------- names
struct DAi { int flags, family, type, proto; u32 len; char* canon; void* addr; DAi* next; }; static_assert(sizeof(DAi) == 48);
static int eai(int e) { switch (e) { case 0: return 0; case WSATRY_AGAIN: return 2; case WSAEINVAL: return 3; case WSANO_RECOVERY: return 4; case WSAEAFNOSUPPORT: return 5; case WSA_NOT_ENOUGH_MEMORY: return 6; default: return 8; } }
static SV void s_freeaddrinfo(DAi* a) { while (a) { DAi* n = a->next; free(a->canon); free(a->addr); free(a); a = n; } }
static SV int s_getaddrinfo(const char* h, const char* sv, const DAi* hint, DAi** o) {
  start(); *o = nullptr; addrinfo hi{}, *r = nullptr; if (hint) { hi.ai_flags = hint->flags & 0x407; hi.ai_family = famw(hint->family); hi.ai_socktype = hint->type; hi.ai_protocol = hint->proto; }
  // Regional matchmaking latency probes aren't needed on a LAN.
  if (!localHost().empty() && h) {
    std::string_view name(h);
    if (name.starts_with("ec2.") && name.ends_with(".amazonaws.com")) h = "127.0.0.1";
    if (name == "gatekeeper.hardlightgames.com") return eai(WSAHOST_NOT_FOUND);
  }
  int e = getaddrinfo(h, sv, &hi, &r); rt_log("getaddrinfo(%s) -> %d", h ? h : "", e); if (e) return eai(e); DAi** t = o;
  for (addrinfo* i = r; i; i = i->ai_next) {
    if (i->ai_family != AF_INET && i->ai_family != AF_INET6) continue; auto* d = (DAi*)calloc(1, sizeof(DAi)); d->flags = i->ai_flags; d->family = famd(i->ai_family); d->type = i->ai_socktype ? i->ai_socktype : 1; d->proto = i->ai_protocol;
    d->len = i->ai_addrlen; d->canon = i->ai_canonname ? _strdup(i->ai_canonname) : nullptr; sockaddr_storage w{}; memcpy(&w, i->ai_addr, i->ai_addrlen); d->addr = malloc(sizeof w); u32 cap = sizeof w; toD(&w, i->ai_addrlen, d->addr, &cap); *t = d; t = &d->next;
  }
  freeaddrinfo(r); return *o ? 0 : 8;
}
static SV int s_getnameinfo(const void* a, u32 n, char* h, u32 hn, char* sv, u32 sn, int fl) { start(); sockaddr_storage w; if (!toW(a, n, &w)) return 5; int f = (fl & 1 ? NI_NOFQDN : 0) | (fl & 2 ? NI_NUMERICHOST : 0) | (fl & 4 ? NI_NAMEREQD : 0) | (fl & 8 ? NI_NUMERICSERV : 0) | (fl & 16 ? NI_DGRAM : 0); return eai(getnameinfo((sockaddr*)&w, n, h, hn, sv, sn, f)); }
static SV const char* s_inet_ntop(int f, const void* a, char* b, u32 n) { start(); const char* r = inet_ntop(famw(f), a, b, n); if (!r) sockerr(); return r; }
static SV int s_inet_pton(int f, const char* t, void* o) { start(); int r = inet_pton(famw(f), t, o); return r < 0 ? sockerr() : r; }
static SV int s_getifaddrs(void** o) { *o = nullptr; return 0; } static SV void s_freeifaddrs(void*) {} static SV u32 s_if_nametoindex(const char*) { return 0; }

#define E(n) {"_" #n, (void*)s_##n}
const Sym g_net[] = {E(socket), E(connect), E(accept), E(shutdown), E(send), E(recvfrom), E(sendmsg), E(recvmsg), E(setsockopt), E(getsockopt), E(poll), {"_select$1050", (void*)s_select}, E(getaddrinfo), E(freeaddrinfo), E(getnameinfo),
  E(inet_ntop), E(inet_pton), E(getifaddrs), E(freeifaddrs), E(if_nametoindex), {nullptr, nullptr}};

// ---------------------------------------------------------------- TLS: the engine hands the game a table of functions (Microsoft calling convention). The game gets the same table
// with System V entry points. Connections and certificate checks stay in the engine's own library and use the Windows certificate store.
struct Er { u32 magic, code; u64 rsv; }; struct Rng { u32 min, max; }; typedef u64 Ref; typedef void V;
struct CbW { size_t (*read)(V*, u8*, size_t, Er*); size_t (*write)(V*, const u8*, size_t, Er*); V* data; };
struct CbS { SV size_t (*read)(V*, u8*, size_t, Er*); SV size_t (*write)(V*, const u8*, size_t, Er*); V* data; };
typedef u32 (*VfW)(V*, Ref, u32, Er*); typedef SV u32 (*VfS)(V*, Ref, u32, Er*);
struct Tls {
  u64 invalid; Rng range; Er (*errCreate)(); V (*errRaise)(Er*, u32); Ref (*keyRef)(V*, Er*); V* (*keyDer)(const u8*, size_t, const u8*, size_t, Er*); V* (*keyPem)(const u8*, size_t, const u8*, size_t, Er*); V (*keyFree)(V*);
  size_t (*certDer)(Ref, u8*, size_t, Er*); Ref (*listRef)(V*, Er*); Ref (*listGet)(Ref, size_t, Er*); V* (*listCreate)(Er*); V (*listAppend)(V*, Ref, Er*); V (*listDer)(V*, const u8*, size_t, Er*); V (*listPem)(V*, const u8*, size_t, Er*); V (*listFree)(V*);
  u32 (*verifyDefault)(Ref, const u8*, size_t, VfW, V*, Er*); u32 (*verifyExplicit)(Ref, Ref, const u8*, size_t, VfW, V*, Er*);
  V* (*server)(Rng, CbW, u64, u64, Er*); V* (*client)(Rng, CbW, const u8*, size_t, Er*); V (*clientAuth)(V*, Ref, Er*);
  V (*setCert)(V*, V (*)(V*, V*, const u8*, size_t, V*, size_t, Ref*, Ref*, Er*), V*, Er*); V (*setTrace)(V*, V (*)(V*, V*, const u8*, size_t), V*, Er*); V (*setVerify)(V*, u32 (*)(V*, Ref, Er*), V*, Er*);
  V (*setSuites)(V*, const u32*, size_t, Er*); u32 (*suite)(V*, Er*); u32 (*proto)(V*, Er*); u32 (*handshake)(V*, Er*); size_t (*read)(V*, u8*, size_t, Er*); size_t (*write)(V*, const u8*, size_t, Er*); V (*notifyClose)(V*, Er*); V (*free)(V*); V (*random)(u8*, size_t, Er*);
};
static_assert(sizeof(Tls) == 0x108); static const Tls* T;
typedef SV V (*CertS)(V*, V*, const u8*, size_t, V*, size_t, Ref*, Ref*, Er*); typedef SV V (*TraceS)(V*, V*, const u8*, size_t); typedef SV u32 (*VerS)(V*, Ref, Er*);
struct Ctx { V* real; CbS io; CertS cert; V* certU; TraceS trace; V* traceU; VerS ver; V* verU; };   // what the game sees as its TLS context
static size_t ioRead(V* u, u8* b, size_t n, Er* e) { auto* c = (Ctx*)u; return c->io.read(c->io.data, b, n, e); }
static size_t ioWrite(V* u, const u8* b, size_t n, Er* e) { auto* c = (Ctx*)u; return c->io.write(c->io.data, b, n, e); }
static V onCert(V* u, V*, const u8* cn, size_t n, V* ca, size_t k, Ref* ch, Ref* key, Er* e) { auto* c = (Ctx*)u; c->cert(c->certU, c, cn, n, ca, k, ch, key, e); }
static V onTrace(V* u, V*, const u8* m, size_t n) { auto* c = (Ctx*)u; c->trace(c->traceU, c, m, n); }
static u32 onVer(V* u, Ref chain, Er* e) { auto* c = (Ctx*)u; return c->ver(c->verU, chain, e); }
struct Vf { VfS f; V* u; }; static u32 onVf(V* u, Ref c, u32 r, Er* e) { auto* v = (Vf*)u; return v->f(v->u, c, r, e); }
static V* made(Ctx* c) { if (c->real) return c; delete c; return nullptr; }
#define C ((Ctx*)c)
static SV Er t0() { return T->errCreate(); } static SV V t1(Er* e, u32 c) { T->errRaise(e, c); } static SV Ref t2(V* k, Er* e) { return T->keyRef(k, e); }
static SV V* t3(const u8* b, size_t n, const u8* p, size_t m, Er* e) { return T->keyDer(b, n, p, m, e); } static SV V* t4(const u8* b, size_t n, const u8* p, size_t m, Er* e) { return T->keyPem(b, n, p, m, e); } static SV V t5(V* k) { T->keyFree(k); }
static SV size_t t6(Ref r, u8* b, size_t n, Er* e) { return T->certDer(r, b, n, e); } static SV Ref t7(V* l, Er* e) { return T->listRef(l, e); } static SV Ref t8(Ref l, size_t i, Er* e) { return T->listGet(l, i, e); } static SV V* t9(Er* e) { return T->listCreate(e); }
static SV V t10(V* l, Ref c, Er* e) { T->listAppend(l, c, e); } static SV V t11(V* l, const u8* b, size_t n, Er* e) { T->listDer(l, b, n, e); } static SV V t12(V* l, const u8* b, size_t n, Er* e) { T->listPem(l, b, n, e); } static SV V t13(V* l) { T->listFree(l); }
static SV u32 t14(Ref ch, const u8* cn, size_t n, VfS f, V* u, Er* e) { Vf v{f, u}; u32 r = T->verifyDefault(ch, cn, n, f ? onVf : nullptr, f ? &v : nullptr, e); rt_log("TLS certificate for %.*s: result %#x, error %u", (int)n, cn ? (const char*)cn : "", r, e->code); return r; }
static SV u32 t15(Ref ch, Ref ca, const u8* cn, size_t n, VfS f, V* u, Er* e) { Vf v{f, u}; return T->verifyExplicit(ch, ca, cn, n, f ? onVf : nullptr, f ? &v : nullptr, e); }
static SV V* t16(Rng r, CbS io, u64 ch, u64 key, Er* e) { auto* c = new Ctx{nullptr, io}; c->real = T->server(r, {ioRead, ioWrite, c}, ch, key, e); return made(c); }
static SV V* t17(Rng r, CbS io, const u8* cn, size_t n, Er* e) { auto* c = new Ctx{nullptr, io}; c->real = T->client(r, {ioRead, ioWrite, c}, cn, n, e); return made(c); }
static SV V t18(V* c, Ref l, Er* e) { T->clientAuth(C->real, l, e); }
static SV V t19(V* c, CertS f, V* u, Er* e) { C->cert = f; C->certU = u; T->setCert(C->real, f ? onCert : nullptr, c, e); }
static SV V t20(V* c, TraceS f, V* u, Er* e) { C->trace = f; C->traceU = u; T->setTrace(C->real, f ? onTrace : nullptr, c, e); }
static SV V t21(V* c, VerS f, V* u, Er* e) { C->ver = f; C->verU = u; T->setVerify(C->real, f ? onVer : nullptr, c, e); }
static SV V t22(V* c, const u32* s, size_t n, Er* e) { T->setSuites(C->real, s, n, e); } static SV u32 t23(V* c, Er* e) { return T->suite(C->real, e); } static SV u32 t24(V* c, Er* e) { return T->proto(C->real, e); }
static SV u32 t25(V* c, Er* e) { return T->handshake(C->real, e); } static SV size_t t26(V* c, u8* b, size_t n, Er* e) { return T->read(C->real, b, n, e); } static SV size_t t27(V* c, const u8* b, size_t n, Er* e) { return T->write(C->real, b, n, e); }
static SV V t28(V* c, Er* e) { T->notifyClose(C->real, e); } static SV V t29(V* c) { if (!c) return; T->free(C->real); delete C; } static SV V t30(u8* b, size_t n, Er* e) { T->random(b, n, e); }
const void* net_tls(const void* engine) {
  static struct { u64 invalid; Rng range; void* f[31]; } g; static_assert(sizeof g == sizeof(Tls)); T = (const Tls*)engine; if (!T) return nullptr; g.invalid = T->invalid; g.range = T->range;
  void* f[] = {(void*)t0, (void*)t1, (void*)t2, (void*)t3, (void*)t4, (void*)t5, (void*)t6, (void*)t7, (void*)t8, (void*)t9, (void*)t10, (void*)t11, (void*)t12, (void*)t13, (void*)t14, (void*)t15, (void*)t16, (void*)t17, (void*)t18, (void*)t19, (void*)t20,
    (void*)t21, (void*)t22, (void*)t23, (void*)t24, (void*)t25, (void*)t26, (void*)t27, (void*)t28, (void*)t29, (void*)t30};
  static_assert(sizeof f == sizeof g.f); void* const* have = (void* const*)&T->errCreate; for (int i = 0; i < 31; i++) g.f[i] = have[i] ? f[i] : nullptr; return &g;
}
