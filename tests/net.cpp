// Socket layer against a local echo server: Darwin structures in, Darwin results out. No outside network.
#include "../src/net.cpp"
#include <stdarg.h>
#include <thread>
uint16_t mp_start() { return 0; }                             // the lobby server is tested by test_multiplayer.py
static int g_err, fails; int rt_fail(int e) { g_err = e; return -1; } void rt_log(const char*, ...) {}
#define CK(x) do { if (!(x)) { printf("FAIL line %d: %s (errno %d)\n", __LINE__, #x, g_err); fails++; } } while (0)
static void server(SOCKET l) { SOCKET c = accept(l, nullptr, nullptr); char b[4096]; int n; while ((n = recv(c, b, sizeof b, 0)) > 0) send(c, b, n, 0); closesocket(c); closesocket(l); }
static int run(int fam) {
  start(); SOCKET l = socket(famw(fam), SOCK_STREAM, 0); sockaddr_storage a{}; a.ss_family = famw(fam); if (fam == 30) ((sockaddr_in6*)&a)->sin6_addr = in6addr_loopback; else ((sockaddr_in*)&a)->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int n = fam == 30 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in); if (bind(l, (sockaddr*)&a, n)) { printf("skipped family %d: not available\n", fam); return 0; } listen(l, 1); getsockname(l, (sockaddr*)&a, &n);
  u8 d[128]; u32 dn = sizeof d; toD(&a, n, d, &dn); CK(d[0] == n && d[1] == fam); std::thread th(server, l);
  int s = s_socket(fam, 1, 6); CK(s >= NET_BASE); int one = 1; CK(!s_setsockopt(s, 0xffff, 0x1022, &one, 4)); CK(!s_setsockopt(s, 6, 1, &one, 4)); int v = 0; u32 vn = 4; CK(!s_getsockopt(s, 6, 1, &v, &vn) && v == 1 && vn == 4);
  CK(net_fcntl(s, 3, 0) == 2); CK(!net_fcntl(s, 4, 6)); CK(net_fcntl(s, 3, 0) == 6);
  int r = s_connect(s, d, n); CK(r == 0 || g_err == 36); DPoll p{s, 4, 0}; CK(s_poll(&p, 1, 3000) == 1 && p.rev == 4); vn = 4; CK(!s_getsockopt(s, 0xffff, 0x1007, &v, &vn) && v == 0); vn = 4; CK(!s_getsockopt(s, 0xffff, 0x1008, &v, &vn) && v == 1);
  char b[64]; CK(s_recvfrom(s, b, 64, 0, nullptr, nullptr) == -1 && g_err == 35); CK(s_send(s, "hello", 5, 0) == 5); p = {s, 1, 0}; CK(s_poll(&p, 1, 3000) == 1 && p.rev == 1);
  int av = 0; CK(!net_ioctl(s, 0x4004667f, &av) && av == 5); CK(s_recvfrom(s, b, 64, 2, nullptr, nullptr) == 5); CK(net_read(s, b, 64) == 5 && !memcmp(b, "hello", 5)); CK(!net_fcntl(s, 4, 2));
  DTv tv{0, 200000, 0}; CK(!s_setsockopt(s, 0xffff, 0x1006, &tv, 16)); DTv t2{}; vn = 16; CK(!s_getsockopt(s, 0xffff, 0x1006, &t2, &vn) && t2.us == 200000 && vn == 16);
  char x[3], y[8]; DIov iv[2] = {{(void*)"ab", 2}, {(void*)"cdef", 4}}, ov[2] = {{x, 3}, {y, 8}}; DMsg m{nullptr, 0, iv, 2, nullptr, 0, 0}, o{nullptr, 0, ov, 2, nullptr, 0, 0}; CK(s_sendmsg(s, &m, 0) == 6); CK(s_recvmsg(s, &o, 0) == 6 && !memcmp(x, "abc", 3) && !memcmp(y, "def", 3));
  int q[2]; CK(!net_pipe(q)); CK(!net_fcntl(q[0], 4, 4)); CK(net_read(q[0], b, 64) == -1 && g_err == 35); DPoll two[3] = {{q[0], 1, 0}, {-1, 1, 0}, {s, 1, 0}}; CK(s_poll(two, 3, 50) == 0);
  std::thread wk([&] { Sleep(50); net_write(q[1], "c", 1); }); CK(s_poll(two, 3, 3000) == 1 && two[0].rev == 1 && !two[2].rev); wk.join(); CK(net_read(q[0], b, 64) == 1); net_close(q[0]); net_close(q[1]);
  CK(!s_shutdown(s, 1)); th.join(); CK(net_read(s, b, 64) == 0); CK(!net_close(s)); CK(net_close(s) == -1 && g_err == 9); p = {s, 1, 0}; CK(s_poll(&p, 1, 0) == 1 && p.rev == 0x20);
  // refused: the port is closed now; the poll must report it
  s = s_socket(fam, 1, 6); net_fcntl(s, 4, 6); r = s_connect(s, d, n); CK(r == -1 && g_err == 36); p = {s, 4, 0}; CK(s_poll(&p, 1, 8000) == 1 && (p.rev & 0x18)); vn = 4; s_getsockopt(s, 0xffff, 0x1007, &v, &vn); CK(v == 61); net_close(s); return 0;
}
int main() {
  run(2); run(30); DAi h{0x402, 0, 1, 0, 0, nullptr, nullptr, nullptr}, *r = nullptr; CK(!s_getaddrinfo("localhost", nullptr, &h, &r) && r); for (DAi* i = r; i; i = i->next) CK(((u8*)i->addr)[1] == i->family && (i->family == 2 || i->family == 30)); s_freeaddrinfo(r);
  u8 a6[16]; char t[64]; CK(s_inet_pton(30, "2001:db8::1", a6) == 1); CK(!strcmp(s_inet_ntop(30, a6, t, 64), "2001:db8::1")); CK(s_inet_pton(2, "nope", a6) == 0); printf(fails ? "net FAILED %d\n" : "net ok\n", fails); return fails != 0;
}
