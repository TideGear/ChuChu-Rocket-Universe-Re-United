#include "rt.h"
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <math.h>
#include <float.h>
#include <sys/stat.h>
#include <time.h>
#include <process.h>
#include <ntsecapi.h>
#include <atomic>
#include <map>
#include <mutex>
#include <vector>
// ---------------------------------------------------------------- errno (Darwin numbering)
static thread_local int t_errno;
static SV int* m_error() { return &t_errno; }
static int derr(int e) {
  switch (e) { case EAGAIN: return 35; case EDEADLK: return 11; case ENAMETOOLONG: return 63; case ENOLCK: return 77; case ENOSYS: return 78; case ENOTEMPTY: return 66;
    case EILSEQ: return 92; default: return e < 35 ? e : 5; }
}
static int fail(int e) { t_errno = e; return -1; } int rt_fail(int e) { return fail(e); }
static int cerr() { return fail(derr(errno)); }
static int werr() { DWORD e = GetLastError(); return fail(e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_INVALID_NAME ? 2 : e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION ? 13 : e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS ? 17 : e == ERROR_DIR_NOT_EMPTY ? 66 : 5); }

// ---------------------------------------------------------------- math
#define M1(n) static SV double m_##n(double a) { return n(a); }
#define F1(n) static SV float m_##n(float a) { return n(a); }
M1(acos) M1(ceil) M1(cos) M1(exp) M1(floor) M1(log) M1(log10) M1(logb) M1(sin) M1(tan)
F1(acosf) F1(ceilf) F1(cosf) F1(exp2f) F1(expf) F1(floorf) F1(log10f) F1(logf) F1(sinf) F1(tanf)
static SV double m_atan2(double a, double b) { return atan2(a, b); } static SV float m_atan2f(float a, float b) { return atan2f(a, b); }
static SV double m_fmod(double a, double b) { return fmod(a, b); } static SV float m_fmodf(float a, float b) { return fmodf(a, b); }
static SV double m_pow(double a, double b) { return pow(a, b); } static SV float m_powf(float a, float b) { return powf(a, b); }
static SV double m_hypot(double a, double b) { return hypot(a, b); } static SV double m_modf(double a, double* b) { return modf(a, b); }
static SV double m_scalbn(double a, int b) { return scalbn(a, b); } static SV double m_difftime(i64 a, i64 b) { return (double)(a - b); }
static SV div_t m_div(int a, int b) { return div(a, b); }

// ---------------------------------------------------------------- heap
static std::mutex g_alm; static std::map<void*, void*> g_al; static std::atomic<int> g_aln;
static SV void* m_malloc(size_t n) { return malloc(n ? n : 1); }
static SV void* m_calloc(size_t a, size_t b) { return calloc(a ? a : 1, b ? b : 1); }
static SV void m_free(void* p) {
  if (((uintptr_t)p & 31) == 0 && p && g_aln.load(std::memory_order_relaxed)) {
    std::lock_guard<std::mutex> l(g_alm); auto i = g_al.find(p);
    if (i != g_al.end()) { free(i->second); g_al.erase(i); g_aln--; return; }
  }
  free(p);
}
static SV void* m_realloc(void* p, size_t n) { return realloc(p, n ? n : 1); }
static SV int m_posix_memalign(void** o, size_t a, size_t n) {
  if (a <= 16) { *o = malloc(n ? n : 1); return *o ? 0 : 12; }
  char* r = (char*)malloc(n + a); if (!r) return 12;
  void* q = (void*)(((uintptr_t)r + a) & ~(uintptr_t)(a - 1)); std::lock_guard<std::mutex> l(g_alm); g_al[q] = r; g_aln++; *o = q; return 0;
}
// ---------------------------------------------------------------- memory / strings
static SV void* m_memcpy(void* d, const void* s, size_t n) { return memmove(d, s, n); }
static SV void* m_memset(void* d, int c, size_t n) { return memset(d, c, n); } static SV void m_bzero(void* d, size_t n) { memset(d, 0, n); }
static SV int m_memcmp(const void* a, const void* b, size_t n) { return memcmp(a, b, n); } static SV const void* m_memchr(const void* a, int c, size_t n) { return memchr(a, c, n); }
static SV void* m_memmove_chk(void* d, const void* s, size_t n, size_t) { return memmove(d, s, n); } static SV void* m_memset_chk(void* d, int c, size_t n, size_t) { return memset(d, c, n); }
static SV void m_memset_pattern16(void* d, const void* p, size_t n) { u8* o = (u8*)d; for (; n >= 16; n -= 16, o += 16) memcpy(o, p, 16); memcpy(o, p, n); }
static SV const char* m_strchr(const char* s, int c) { return strchr(s, c); } static SV const char* m_strrchr(const char* s, int c) { return strrchr(s, c); }
static SV int m_strcmp(const char* a, const char* b) { return strcmp(a, b); } static SV int m_strncmp(const char* a, const char* b, size_t n) { return strncmp(a, b, n); }
static SV char* m_strcpy(char* a, const char* b) { return strcpy(a, b); } static SV char* m_strncpy(char* a, const char* b, size_t n) { return strncpy(a, b, n); }
static SV size_t m_strlcpy(char* d, const char* s, size_t n) { size_t l = strlen(s); if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, s, c); d[c] = 0; } return l; }
static SV size_t m_strlen(const char* s) { return strlen(s); } static SV const char* m_strstr(const char* a, const char* b) { return strstr(a, b); }
static SV long long m_strtol(const char* s, char** e, int b) { return strtoll(s, e, b); } static SV unsigned long long m_strtoul(const char* s, char** e, int b) { return strtoull(s, e, b); }
static SV int m_atoi(const char* s) { return atoi(s); } static SV long long m_atol(const char* s) { return atoll(s); }
typedef SV int (*svcmp)(const void*, const void*);
static SV void* m_bsearch(const void* k, const void* b, size_t n, size_t w, svcmp c) {
  size_t lo = 0, hi = n; while (lo < hi) { size_t m = (lo + hi) / 2; const char* p = (const char*)b + m * w; int r = c(k, p); if (!r) return (void*)p; if (r < 0) hi = m; else lo = m + 1; } return nullptr;
}
// Darwin _RuneLocale: inlined ctype macros index __runetype at offset 60
struct Rune { char magic[8], enc[32]; void *sg, *sp; int inval; u32 type[256]; int lower[256], upper[256]; char pad[256]; };
static_assert(offsetof(Rune, type) == 60);
static Rune g_rune;
static bool rune_init() {
  memcpy(g_rune.magic, "RuneMagA", 8);
  for (int c = 0; c < 256; c++) {
    u32 f = 0; g_rune.lower[c] = g_rune.upper[c] = c; if (c > 127) continue;
    bool U = c >= 'A' && c <= 'Z', L = c >= 'a' && c <= 'z', D = c >= '0' && c <= '9'; int l = c | 32;
    if (U || L) f |= 0x100; if (c < 32 || c == 127) f |= 0x200; if (D) f |= 0x400 | (c - '0'); if (c > 32 && c < 127) f |= 0x800; if (L) f |= 0x1000; if (U) f |= 0x8000;
    if (c > 32 && c < 127 && !U && !L && !D) f |= 0x2000; if (c == 32 || (c >= 9 && c <= 13)) f |= 0x4000; if (D || (l >= 'a' && l <= 'f')) f |= 0x10000 | (D ? 0 : l - 'a' + 10);
    if (c == 32 || c == 9) f |= 0x20000; if (c >= 32 && c < 127) f |= 0x40000;
    g_rune.type[c] = f; if (U) g_rune.lower[c] = c + 32; if (L) g_rune.upper[c] = c - 32;
  }
  return true;
}
static bool g_ri = rune_init();
static SV int m_maskrune(int c, unsigned long long f) { return c >= 0 && c < 256 ? g_rune.type[c] & f : 0; }
static SV int m_tolower(int c) { return c >= 0 && c < 256 ? g_rune.lower[c] : c; }

// ---------------------------------------------------------------- printf family (System V va_list)
struct SvVa { u32 gp, fp; u8 *over, *save; };
static u64 va_i(SvVa* v) { if (v->gp < 48) { u64 r = *(u64*)(v->save + v->gp); v->gp += 8; return r; } u64 r = *(u64*)v->over; v->over += 8; return r; }
static double va_d(SvVa* v) { if (v->fp < 176) { double r = *(double*)(v->save + v->fp); v->fp += 16; return r; } double r = *(double*)v->over; v->over += 8; return r; }
static SV int m_vsnprintf(char* out, size_t cap, const char* f, SvVa* ap) {
  std::string o; char buf[512];
  while (*f) {
    if (*f != '%') { o += *f++; continue; }
    if (f[1] == '%') { o += '%'; f += 2; continue; }
    std::string s = "%"; f++;
    while (*f && strchr("-+ #0'", *f)) s += *f++;
    if (*f == '*') { s += std::to_string((int)va_i(ap)); f++; } else while (*f >= '0' && *f <= '9') s += *f++;
    int prec = -1;
    if (*f == '.') { f++; if (*f == '*') { prec = (int)va_i(ap); f++; } else { prec = 0; while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; } if (prec >= 0) s += "." + std::to_string(prec); }
    int lng = 0, sh = 0; for (;; f++) { if (*f == 'l' || *f == 'z' || *f == 'j' || *f == 't' || *f == 'q') lng = 1; else if (*f == 'h') sh++; else if (*f != 'L') break; }
    char c = *f; if (!c) break; f++;
    switch (c) {
      case 'd': case 'i': { i64 v = (i64)va_i(ap); if (!lng) v = (int)v; if (sh == 1) v = (short)v; if (sh > 1) v = (signed char)v; s += "lld"; snprintf(buf, sizeof buf, s.c_str(), v); o += buf; break; }
      case 'u': case 'x': case 'X': case 'o': { u64 v = va_i(ap); if (!lng) v = (u32)v; if (sh == 1) v = (u16)v; if (sh > 1) v = (u8)v; s += "ll"; s += c; snprintf(buf, sizeof buf, s.c_str(), v); o += buf; break; }
      case 'c': o += (char)va_i(ap); break;
      case 'p': snprintf(buf, sizeof buf, "0x%llx", va_i(ap)); o += buf; break;
      case 's': { const char* v = (const char*)va_i(ap); if (!v) v = "(null)"; std::string t(v, prec >= 0 ? strnlen(v, prec) : strlen(v)); size_t d = s.find('.'); if (d != s.npos) s.resize(d); int w = atoi(s.c_str() + 1 + strspn(s.c_str() + 1, "+ #0'"));
        size_t aw = w < 0 ? -w : w; if (t.size() < aw) t.insert(w < 0 ? t.size() : 0, aw - t.size(), ' '); o += t; break; }
      default: s += c; snprintf(buf, sizeof buf, s.c_str(), va_d(ap)); o += buf;
    }
  }
  if (cap) { size_t n = o.size() < cap - 1 ? o.size() : cap - 1; memcpy(out, o.data(), n); out[n] = 0; }
  return (int)o.size();
}
static SV int m_vsnprintf_chk(char* o, size_t n, int, size_t, const char* f, SvVa* v) { return m_vsnprintf(o, n, f, v); }
extern "C" SV int ccr_sprintf_v(char* o, const char* f, SvVa* v) { return m_vsnprintf(o, 1 << 30, f, v); }
extern "C" SV int ccr_snprintf_v(char* o, size_t n, const char* f, SvVa* v) { return m_vsnprintf(o, n, f, v); }
#define VTHUNK(name, target, gpoff, vareg) asm(".text\n.globl " name "\n" name ":\n sub $216, %rsp\n mov %rdi, (%rsp)\n mov %rsi, 8(%rsp)\n mov %rdx, 16(%rsp)\n mov %rcx, 24(%rsp)\n mov %r8, 32(%rsp)\n mov %r9, 40(%rsp)\n" \
  " movaps %xmm0, 48(%rsp)\n movaps %xmm1, 64(%rsp)\n movaps %xmm2, 80(%rsp)\n movaps %xmm3, 96(%rsp)\n movaps %xmm4, 112(%rsp)\n movaps %xmm5, 128(%rsp)\n movaps %xmm6, 144(%rsp)\n movaps %xmm7, 160(%rsp)\n" \
  " movl $" gpoff ", 176(%rsp)\n movl $48, 180(%rsp)\n lea 224(%rsp), %rax\n mov %rax, 184(%rsp)\n mov %rsp, 192(%rsp)\n lea 176(%rsp), " vareg "\n call " target "\n add $216, %rsp\n ret\n");
VTHUNK("m_sprintf", "ccr_sprintf_v", "16", "%rdx")
VTHUNK("m_snprintf", "ccr_snprintf_v", "24", "%rcx")
extern "C" void m_sprintf(); extern "C" void m_snprintf();
// _setjmp is only used by the GC to spill callee-saved registers; nothing longjmps.
asm(".text\n.globl m_setjmp\nm_setjmp:\n mov %rbx,(%rdi)\n mov %rbp,8(%rdi)\n mov %rsp,16(%rdi)\n mov %r12,24(%rdi)\n mov %r13,32(%rdi)\n mov %r14,40(%rdi)\n mov %r15,48(%rdi)\n mov (%rsp),%rax\n mov %rax,56(%rdi)\n xor %eax,%eax\n ret\n");
extern "C" void m_setjmp();

// ---------------------------------------------------------------- environment / process
static SV const char* m_getenv(const char* n) {
  static std::string home, tmp; static std::once_flag o;
  std::call_once(o, [] { wchar_t b[1024]; auto g = [&](const wchar_t* v, std::string& s) { b[0] = 0; GetEnvironmentVariableW(v, b, 1024); s = rt_utf8(b); for (char& c : s) if (c == '\\') c = '/'; }; g(L"USERPROFILE", home); g(L"TEMP", tmp); });
  if (!strcmp(n, "HOME")) return home.c_str(); if (!strcmp(n, "TMPDIR")) return tmp.c_str();
  return getenv(n);
}
static SV int m_setenv(const char* n, const char* v, int ow) { if (!ow && getenv(n)) return 0; return _putenv_s(n, v); } static SV int m_unsetenv(const char* n) { return _putenv_s(n, ""); }
static char* g_noenv[1]; static char** g_envp = g_noenv; static SV char*** m_NSGetEnviron() { return &g_envp; }
static SV int m_NSGetExecutablePath(char* b, u32* n) { wchar_t w[1024]; GetModuleFileNameW(nullptr, w, 1024); std::string s = rt_utf8(w); for (char& c : s) if (c == '\\') c = '/'; if (*n < s.size() + 1) { *n = s.size() + 1; return -1; } strcpy(b, s.c_str()); return 0; }
static SV void m_abort() { rt_log("abort() called by game code"); RaiseException(0xE0434352, EXCEPTION_NONCONTINUABLE, 0, nullptr); TerminateProcess(GetCurrentProcess(), 3); }
static SV void m_exit(int c) { exit(c); } static SV int m_atexit(void*) { return 0; }
static SV void m_assert(const char* f, const char* file, int l, const char* e) { rt_log("assert failed: %s (%s:%d) %s", e, file, l, f ? f : ""); m_abort(); }
static SV int m_getpid() { return GetCurrentProcessId(); } static SV int m_getpagesize() { return 4096; }
static SV int m_gethostname(char* b, size_t n) { DWORD k = n; char t[256] = "localhost"; DWORD m = 256; GetComputerNameA(t, &m); m_strlcpy(b, t, k); return 0; }
static SV int m_getdomainname(char* b, int n) { if (n) *b = 0; return 0; }
static SV int m_uname(char* u) { memset(u, 0, 1280); strcpy(u, "Darwin"); m_gethostname(u + 256, 256); strcpy(u + 512, "18.7.0"); strcpy(u + 768, "Darwin Kernel Version 18.7.0"); strcpy(u + 1024, "x86_64"); return 0; }
static SV int m_proc_name(int, char* b, u32 n) { return m_strlcpy(b, "ChuChuRocket", n); }
static int ncpu() { SYSTEM_INFO s; GetSystemInfo(&s); return s.dwNumberOfProcessors; }
static u64 physmem() { MEMORYSTATUSEX m{sizeof m}; GlobalMemoryStatusEx(&m); return m.ullTotalPhys; }
static SV i64 m_sysconf(int n) { switch (n) { case 29: return 4096; case 57: case 58: return ncpu(); case 200: return physmem() / 4096; case 5: return 1024; case 2: return 100; } rt_log("sysconf(%d)", n); return fail(22); }
static SV int m_sysctl(int* mib, u32 n, void* o, size_t* ol, void*, size_t) {
  if (n >= 2 && mib[0] == 6 && ol) { u64 v = 0; int w = 4; switch (mib[1]) { case 3: case 25: v = ncpu(); break; case 7: v = 4096; break; case 24: v = physmem(); w = 8; break; default: rt_log("sysctl hw.%d", mib[1]); return fail(2); }
    if (o) { if (*ol >= 8 && w == 8) *(u64*)o = v; else *(u32*)o = (u32)v; } *ol = w; return 0; }
  if (o && ol) memset(o, 0, *ol); if (n >= 3 && mib[0] == 1 && mib[1] == 14) return 0; return fail(2);
}
static SV int m_getrlimit(int r, u64* l) { l[0] = l[1] = r == 8 ? 10240 : (u64)1 << 40; if (r == 3) { ULONG_PTR a, b; GetCurrentThreadStackLimits(&a, &b); l[0] = l[1] = b - a; } return 0; }
static SV int m_getrusage(int, i64* u) { memset(u, 0, 144); FILETIME a, b, k, s; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &s); auto f = [](FILETIME t, i64* o) { u64 v = ((u64)t.dwHighDateTime << 32 | t.dwLowDateTime) / 10; o[0] = v / 1000000; *(int*)&o[1] = v % 1000000; }; f(s, u); f(k, u + 2); return 0; }
static SV int m_sigaction(int, void*, void* o) { if (o) memset(o, 0, 16); return 0; } static SV void* m_signal(int, void*) { return nullptr; }
static SV void* m_setlocale(int, const char*) { static char c[] = "C"; return c; } static SV void* m_newlocale(int, const char*, void*) { return (void*)1; } static SV int m_freelocale(void*) { return 0; }
static SV int m_backtrace(void** b, int n) { return RtlCaptureStackBackTrace(1, n, b, nullptr); }
static SV void m_stack_chk_fail() { rt_log("stack smashing detected"); m_abort(); }
static u64 g_guard = 0x00aeffc3a51d7e00ull;

// ---------------------------------------------------------------- time
struct DTm { int f[9]; int pad; i64 off; const char* zone; };
static void tm_to(const tm& t, DTm* d, i64 off, const char* z) { memcpy(d->f, &t, 36); d->off = off; d->zone = z; }
static tm tm_from(const DTm* d) { tm t{}; memcpy(&t, d->f, 36); return t; }
static thread_local DTm t_tm; static thread_local char t_zone[8];
static SV DTm* m_gmtime(const i64* t) { tm r{}; _gmtime64_s(&r, t); tm_to(r, &t_tm, 0, "UTC"); return &t_tm; }
static std::string abbr(const wchar_t* w) { std::string s; for (const wchar_t* p = w; *p; p++) if ((p == w || p[-1] == ' ') && *p < 128) s += (char)*p; return s.size() < 2 ? "LCL" : s.substr(0, 6); }
static SV DTm* m_localtime(const i64* t) {
  tm r{}; _localtime64_s(&r, t); tm c = r; c.tm_isdst = 0; i64 off = _mkgmtime64(&c) - *t; TIME_ZONE_INFORMATION z; GetTimeZoneInformation(&z);
  strcpy(t_zone, abbr(r.tm_isdst > 0 ? z.DaylightName : z.StandardName).c_str()); tm_to(r, &t_tm, off, t_zone); return &t_tm;
}
static SV i64 m_mktime(DTm* d) { tm t = tm_from(d); i64 r = _mktime64(&t); if (r != -1) { DTm k = t_tm; DTm* l = m_localtime(&r); *d = *l; t_tm = k; } return r; }
static SV size_t m_strftime(char* b, size_t n, const char* f, const DTm* d) { tm t = tm_from(d); return strftime(b, n, f, &t); }
static SV i64 m_time(i64* o) { i64 t = _time64(nullptr); if (o) *o = t; return t; }
static SV i64 m_clock() { return (i64)clock() * (1000000 / CLOCKS_PER_SEC); }
static u64 now100() { FILETIME f; GetSystemTimePreciseAsFileTime(&f); return ((u64)f.dwHighDateTime << 32 | f.dwLowDateTime) - 116444736000000000ull; }
static SV int m_gettimeofday(i64* tv, void*) { u64 v = now100(); tv[0] = v / 10000000; *(int*)&tv[1] = v % 10000000 / 10; return 0; }
static SV u64 m_mach_absolute_time() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; QueryPerformanceCounter(&c); return (u64)(c.QuadPart / f.QuadPart) * 1000000000ull + (u64)(c.QuadPart % f.QuadPart) * 1000000000ull / f.QuadPart; }
static SV int m_mach_timebase_info(u32* i) { i[0] = i[1] = 1; return 0; }
static SV int m_nanosleep(const i64* t, i64* r) { if (r) r[0] = r[1] = 0; u64 ms = t[0] * 1000 + (t[1] + 999999) / 1000000; if (!ms) SwitchToThread(); else Sleep((DWORD)ms); return 0; }
static SV int m_sched_yield() { SwitchToThread(); return 0; }

// ---------------------------------------------------------------- virtual memory
static DWORD prot(int p) { return p == 0 ? PAGE_NOACCESS : p & 4 ? PAGE_EXECUTE_READWRITE : p & 2 ? PAGE_READWRITE : PAGE_READONLY; }
static HANDLE fdh(int fd) { return (HANDLE)_get_osfhandle(fd); }
static void regions(char* a, size_t n, void (*f)(char*, size_t, int), int x) { while (n) { MEMORY_BASIC_INFORMATION m; if (!VirtualQuery(a, &m, sizeof m)) return; size_t k = (char*)m.BaseAddress + m.RegionSize - a; if (k > n) k = n; f(a, k, x); a += k; n -= k; } }
static SV void* m_mmap(char* a, size_t n, int pr, int fl, int fd, i64 off) {
  n = (n + 4095) & ~(size_t)4095;
  if (fl & 0x10) { regions(a, n, [](char* p, size_t k, int q) { if (!q) VirtualFree(p, k, MEM_DECOMMIT); else VirtualAlloc(p, k, MEM_COMMIT, prot(q)); }, pr); return a; }
  if (fl & 0x1000 || fd < 0) { void* r = VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, prot(pr)); if (!r) { fail(12); return (void*)-1; } return r; }
  char* r = (char*)VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); if (!r) { fail(12); return (void*)-1; }
  if (fl & 1 && pr & 2) rt_log("warning: writable shared mapping requested; changes will not reach the file");
  for (size_t d = 0; d < n;) { OVERLAPPED o{}; o.Offset = (DWORD)(off + d); o.OffsetHigh = (off + d) >> 32; DWORD g = 0; if (!ReadFile(fdh(fd), r + d, (DWORD)std::min<size_t>(n - d, 1 << 28), &g, &o) || !g) break; d += g; }
  if (!off) net_local_metadata(r, n);
  DWORD x; if (!(pr & 2)) VirtualProtect(r, n, prot(pr), &x); return r;
}
static SV int m_munmap(char* a, size_t n) { MEMORY_BASIC_INFORMATION m; n = (n + 4095) & ~(size_t)4095; if (VirtualQuery(a, &m, sizeof m) && m.AllocationBase == a && m.RegionSize <= n && VirtualFree(a, 0, MEM_RELEASE)) return 0; VirtualFree(a, n, MEM_DECOMMIT); return 0; }
static SV int m_mprotect(char* a, size_t n, int p) { regions(a, (n + 4095) & ~(size_t)4095, [](char* q, size_t k, int x) { MEMORY_BASIC_INFORMATION m; VirtualQuery(q, &m, sizeof m); DWORD o; if (m.State == MEM_COMMIT) VirtualProtect(q, k, prot(x), &o); else if (x) VirtualAlloc(q, k, MEM_COMMIT, prot(x)); }, p); return 0; }

// ---------------------------------------------------------------- files
enum { FD_RANDOM = 0x7001 };
struct DStat { int dev; u16 mode, nlink; u64 ino; u32 uid, gid; int rdev, pad; i64 at[2], mt[2], ct[2], bt[2]; i64 size, blocks; int blksize; u32 flags, gen; int sp; i64 q[2]; };
static_assert(sizeof(DStat) == 144 && offsetof(DStat, size) == 96);
static void ftime(FILETIME f, i64* o) { u64 v = ((u64)f.dwHighDateTime << 32 | f.dwLowDateTime) - 116444736000000000ull; o[0] = v / 10000000; o[1] = v % 10000000 * 100; }
static void fillstat(DStat* s, DWORD attr, FILETIME c, FILETIME a, FILETIME w, u64 size, u64 ino) {
  memset(s, 0, sizeof *s); bool d = attr & FILE_ATTRIBUTE_DIRECTORY; s->mode = d ? 0040755 : attr & FILE_ATTRIBUTE_READONLY ? 0100444 : 0100644; s->nlink = 1; s->ino = ino; s->uid = s->gid = 501;
  ftime(a, s->at); ftime(w, s->mt); ftime(w, s->ct); ftime(c, s->bt); s->size = d ? 0 : size; s->blocks = (size + 511) / 512; s->blksize = 4096;
}
static SV int m_stat(const char* p, DStat* s) { WIN32_FILE_ATTRIBUTE_DATA d; std::wstring w = rt_wpath(p); if (!GetFileAttributesExW(w.c_str(), GetFileExInfoStandard, &d)) return werr(); u64 h = 1469598103934665603ull; for (wchar_t c : w) h = (h ^ towlower(c)) * 1099511628211ull; fillstat(s, d.dwFileAttributes, d.ftCreationTime, d.ftLastAccessTime, d.ftLastWriteTime, (u64)d.nFileSizeHigh << 32 | d.nFileSizeLow, h); return 0; }
static SV int m_fstat(int fd, DStat* s) {
  if (fd == FD_RANDOM || (fd >= 0 && fd < 3)) { memset(s, 0, sizeof *s); s->mode = 0020666; return 0; }
  BY_HANDLE_FILE_INFORMATION i; if (!GetFileInformationByHandle(fdh(fd), &i)) return fail(9); fillstat(s, i.dwFileAttributes, i.ftCreationTime, i.ftLastAccessTime, i.ftLastWriteTime, (u64)i.nFileSizeHigh << 32 | i.nFileSizeLow, (u64)i.nFileIndexHigh << 32 | i.nFileIndexLow); return 0;
}
static SV int m_open(const char* p, int fl, int mode) {
  if (!strcmp(p, "/dev/urandom") || !strcmp(p, "/dev/random")) return FD_RANDOM;
  DWORD acc = (fl & 3) == 0 ? GENERIC_READ : (fl & 3) == 1 ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
  DWORD disp = fl & 0x200 ? (fl & 0x800 ? CREATE_NEW : fl & 0x400 ? CREATE_ALWAYS : OPEN_ALWAYS) : fl & 0x400 ? TRUNCATE_EXISTING : OPEN_EXISTING;
  HANDLE h = CreateFileW(rt_wpath(p).c_str(), acc, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, disp, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return werr();
  int fd = _open_osfhandle((intptr_t)h, _O_BINARY | (fl & 8 ? _O_APPEND : 0) | ((fl & 3) == 0 ? _O_RDONLY : 0)); if (fd < 0) { CloseHandle(h); return fail(24); } return fd;
}
static SV int m_close(int fd) { if (fd >= NET_BASE) return net_close(fd); if (fd == FD_RANDOM) return 0; return _close(fd) ? cerr() : 0; }
static SV i64 m_read(int fd, void* b, size_t n) { if (fd >= NET_BASE) return net_read(fd, b, n); if (fd == FD_RANDOM) { RtlGenRandom(b, (ULONG)n); return n; } int r = _read(fd, b, (unsigned)std::min<size_t>(n, 1 << 30)); return r < 0 ? cerr() : r; }
static SV i64 m_write(int fd, const void* b, size_t n) { if (fd >= NET_BASE) return net_write(fd, b, n); if (fd == 1 || fd == 2) { rt_log("stdout: %.*s", (int)n, (const char*)b); return n; } int r = _write(fd, b, (unsigned)std::min<size_t>(n, 1 << 30)); return r < 0 ? cerr() : r; }
static SV i64 m_lseek(int fd, i64 o, int w) { i64 r = _lseeki64(fd, o, w); return r < 0 ? cerr() : r; }
static SV int m_ftruncate(int fd, i64 n) { return _chsize_s(fd, n) ? cerr() : 0; }
static SV int m_dup(int fd) { int r = _dup(fd); return r < 0 ? cerr() : r; } static SV int m_dup2(int a, int b) { return _dup2(a, b) ? cerr() : b; }
static SV int m_pipe(int* p) { return net_pipe(p); }
static SV int m_fcntl(int fd, int c, i64 a) { return fd >= NET_BASE ? net_fcntl(fd, c, a) : 0; } static SV int m_ioctl(int fd, u64 rq, void* p) { return fd >= NET_BASE ? net_ioctl(fd, rq, p) : fail(25); } static SV int m_isatty(int) { return 0; }
static SV int m_access(const char* p, int m) { DWORD a = GetFileAttributesW(rt_wpath(p).c_str()); if (a == INVALID_FILE_ATTRIBUTES) return werr(); return (m & 2) && (a & FILE_ATTRIBUTE_READONLY) && !(a & FILE_ATTRIBUTE_DIRECTORY) ? fail(13) : 0; }
static SV int m_mkdir(const char* p, int) { return CreateDirectoryW(rt_wpath(p).c_str(), nullptr) ? 0 : werr(); } static SV int m_rmdir(const char* p) { return RemoveDirectoryW(rt_wpath(p).c_str()) ? 0 : werr(); }
static SV int m_unlink(const char* p) { return DeleteFileW(rt_wpath(p).c_str()) ? 0 : werr(); }
static SV char* m_getcwd(char* b, size_t n) { if (!b) b = (char*)malloc(n ? n : 1024); strcpy(b, "/"); return b; }
static SV i64 m_readlink(const char*, char*, size_t) { return fail(22); }
struct DDirent { u64 ino, seek; u16 reclen, namlen; u8 type; char name[1024]; char pad[3]; };
struct DDir { HANDLE h; WIN32_FIND_DATAW d; bool first; DDirent e; };
static SV DDir* m_opendir(const char* p) { auto* d = new DDir{}; std::wstring w = rt_wpath(p); d->h = FindFirstFileW((w + (w.empty() || w.back() != L'\\' ? L"\\*" : L"*")).c_str(), &d->d); if (d->h == INVALID_HANDLE_VALUE) { werr(); delete d; return nullptr; } d->first = true; return d; }
static SV DDirent* m_readdir(DDir* d) { if (!d->first && !FindNextFileW(d->h, &d->d)) return nullptr; d->first = false; d->e.ino = 1; std::string s = rt_utf8(d->d.cFileName); m_strlcpy(d->e.name, s.c_str(), 1024); d->e.namlen = s.size(); d->e.reclen = sizeof(DDirent); d->e.type = d->d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 4 : 8; return &d->e; }
static SV int m_closedir(DDir* d) { FindClose(d->h); delete d; return 0; }
static SV FILE* m_fopen(const char* p, const char* m) { std::wstring wm = rt_wide(m); if (!strchr(m, 'b')) wm += L'b'; FILE* f = _wfopen(rt_wpath(p).c_str(), wm.c_str()); if (!f) cerr(); return f; }
static SV int m_fclose(FILE* f) { return fclose(f); } static SV int m_fflush(FILE* f) { return fflush(f); } static SV size_t m_fread(void* b, size_t s, size_t n, FILE* f) { return fread(b, s, n, f); }
static SV size_t m_fwrite(const void* b, size_t s, size_t n, FILE* f) { return fwrite(b, s, n, f); } static SV int m_fseeko(FILE* f, i64 o, int w) { return _fseeki64(f, o, w); } static SV i64 m_ftello(FILE* f) { return _ftelli64(f); }

// ---------------------------------------------------------------- pthreads
typedef SV void* (*svstart)(void*);
struct Thr { HANDLE h; DWORD tid; svstart fn; void* arg; bool detached; void* top; };
static thread_local Thr* t_self;
static SV Thr* m_pthread_self() { if (!t_self) { t_self = new Thr{}; t_self->tid = GetCurrentThreadId(); ULONG_PTR lo, hi; GetCurrentThreadStackLimits(&lo, &hi); t_self->top = (void*)hi; } return t_self; }
// Mac 1.3.0 reads and writes its thread values straight through gs:[key * 8], where macOS keeps them. On Windows gs is the thread's TEB, whose
// 64 TLS slots start at 0x1480, so a key is a real TLS slot's place in it and the game's own instructions find the right value.
constexpr u64 TEB_TLS = 0x1480 / 8; constexpr int TLS_SLOTS = 64;
struct Key { std::atomic<int> used; SV void (*dtor)(void*); }; static Key g_keys[TLS_SLOTS]; static DWORD g_fls = FLS_OUT_OF_INDEXES; static thread_local bool t_reg;
void rt_thread_exit() { for (int r = 0; r < 4; r++) { bool any = false; for (int i = 0; i < TLS_SLOTS; i++) if (g_keys[i].used) { u64 at = (TEB_TLS + i) * 8; void* v = (void*)__readgsqword(at); if (!v) continue; __writegsqword(at, 0); if (auto d = g_keys[i].dtor) { d(v); any = true; } } if (!any) break; } }
static SV int m_key_create(u64* k, SV void (*d)(void*)) {
  if (g_fls == FLS_OUT_OF_INDEXES) g_fls = FlsAlloc([](void* p) { if (p) rt_thread_exit(); });
  DWORD i = TlsAlloc(); if (i >= TLS_SLOTS) { if (i != TLS_OUT_OF_INDEXES) TlsFree(i); rt_log("no thread storage slot is left"); return 35; }
  g_keys[i].dtor = d; g_keys[i].used = 1; *k = TEB_TLS + i; return 0; }
static SV int m_key_delete(u64 k) { u64 i = k - TEB_TLS; if (i >= TLS_SLOTS || !g_keys[i].used) return 22; g_keys[i].used = 0; g_keys[i].dtor = nullptr; TlsFree((DWORD)i); return 0; }
static SV void* m_getspecific(u64 k) { return (void*)__readgsqword(k * 8); }
static SV int m_setspecific(u64 k, void* v) { if (!t_reg) { t_reg = true; FlsSetValue(g_fls, (void*)1); } __writegsqword(k * 8, (u64)v); return 0; }
static unsigned __stdcall thr_main(void* p) { t_self = (Thr*)p; ULONG_PTR lo, hi; GetCurrentThreadStackLimits(&lo, &hi); t_self->top = (void*)hi; rt_prestack(); t_self->fn(t_self->arg); rt_thread_exit(); return 0; }
static SV int m_pthread_create(Thr** o, void*, svstart f, void* a) { auto* t = new Thr{}; t->fn = f; t->arg = a; unsigned id; t->h = (HANDLE)_beginthreadex(nullptr, 1 << 20, thr_main, t, CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, &id); if (!t->h) { delete t; return 35; } t->tid = id; *o = t; ResumeThread(t->h); return 0; }
static SV int m_pthread_detach(Thr* t) { t->detached = true; return 0; } static SV int m_pthread_equal(Thr* a, Thr* b) { return a == b; } static SV void* m_stackaddr(Thr* t) { return t->top; }
static SV int m_setname(const char* n) { SetThreadDescription(GetCurrentThread(), rt_wide(n).c_str()); return 0; }
struct Mtx { u64 sig; u32 type, owner, count, pad; SRWLOCK l; }; struct Cnd { u64 sig; CONDITION_VARIABLE c; }; struct Rw { u64 sig; SRWLOCK l; u32 writer; };
static SV int m_mutexattr_init(u32* a) { a[0] = 0x4D545841; a[1] = 0; a[2] = 0; return 0; } static SV int m_mutexattr_settype(u32* a, int t) { a[2] = t; return 0; }
static SV int m_mutex_init(Mtx* m, const u32* a) { memset(m, 0, sizeof *m); m->sig = 0x4D555458; m->type = a ? a[2] : 0; return 0; }
static bool recur(Mtx* m) { return m->type == 2 || m->sig == 0x32AAABA2; }
static SV int m_mutex_lock(Mtx* m) { DWORD me = GetCurrentThreadId(); if (m->owner == me) { if (recur(m)) { m->count++; return 0; } if (m->type == 1) return 11; } AcquireSRWLockExclusive(&m->l); m->owner = me; m->count = 1; return 0; }
static SV int m_mutex_unlock(Mtx* m) { if (m->owner != GetCurrentThreadId()) return 1; if (--m->count) return 0; m->owner = 0; ReleaseSRWLockExclusive(&m->l); return 0; }
static SV int m_cond_init(Cnd* c, void*) { memset(c, 0, sizeof *c); c->sig = 0x434F4E44; return 0; } static SV int m_cond_signal(Cnd* c) { WakeConditionVariable(&c->c); return 0; } static SV int m_cond_broadcast(Cnd* c) { WakeAllConditionVariable(&c->c); return 0; }
static int cwait(Cnd* c, Mtx* m, DWORD ms) { u32 n = m->count; m->owner = 0; BOOL ok = SleepConditionVariableSRW(&c->c, &m->l, ms, 0); m->owner = GetCurrentThreadId(); m->count = n; return ok ? 0 : 60; }
static SV int m_cond_wait(Cnd* c, Mtx* m) { cwait(c, m, INFINITE); return 0; }
static DWORD msof(i64 ns) { return ns <= 0 ? 0 : (DWORD)std::min<i64>((ns + 999999) / 1000000, 0x7ffffffe); }
static SV int m_cond_timedwait(Cnd* c, Mtx* m, const i64* t) { return cwait(c, m, msof((t[0] - (i64)(now100() / 10000000)) * 1000000000 + t[1] - (i64)(now100() % 10000000) * 100)); }
static SV int m_cond_timedwait_rel(Cnd* c, Mtx* m, const i64* t) { return cwait(c, m, t[0] > 2000000 ? 0x7ffffffe : msof(t[0] * 1000000000 + t[1])); }
static SV int m_rw_init(Rw* r, void*) { memset(r, 0, sizeof *r); return 0; } static SV int m_rw_rd(Rw* r) { AcquireSRWLockShared(&r->l); return 0; } static SV int m_rw_wr(Rw* r) { AcquireSRWLockExclusive(&r->l); r->writer = GetCurrentThreadId(); return 0; }
static SV int m_rw_un(Rw* r) { if (r->writer == GetCurrentThreadId()) { r->writer = 0; ReleaseSRWLockExclusive(&r->l); } else ReleaseSRWLockShared(&r->l); return 0; }

// ---------------------------------------------------------------- Mach threads (GC stop-the-world). Thread ports are Windows thread ids.
static u32 g_task = 0x103;
static SV u32 m_mach_thread_self() { return GetCurrentThreadId(); }
struct HT { HANDLE h; HT(u32 t) { h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, t); } ~HT() { if (h) CloseHandle(h); } };
static SV int m_thread_suspend(u32 t) { HT h(t); if (!h.h || SuspendThread(h.h) == (DWORD)-1) return 5; alignas(16) CONTEXT c; c.ContextFlags = CONTEXT_CONTROL; GetThreadContext(h.h, &c); return 0; }
static SV int m_thread_resume(u32 t) { HT h(t); return !h.h || ResumeThread(h.h) == (DWORD)-1 ? 5 : 0; }
static SV int m_thread_get_state(u32 t, int flavor, u64* s, u32* n) {
  HT h(t); alignas(16) CONTEXT c; c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER; if (!h.h || !GetThreadContext(h.h, &c)) return 5; if (flavor == 7) { u32* w = (u32*)s; w[0] = 4; w[1] = 42; s++; }
  u64 v[21] = {c.Rax, c.Rbx, c.Rcx, c.Rdx, c.Rdi, c.Rsi, c.Rbp, c.Rsp, c.R8, c.R9, c.R10, c.R11, c.R12, c.R13, c.R14, c.R15, c.Rip, c.EFlags, 0, 0, 0}; memcpy(s, v, sizeof v); if (n) *n = 42; return 0;
}
// ---------------------------------------------------------------- dyld
static SV u32 m_image_count() { return 1; } static SV void* m_image_header(u32 i) { return i ? nullptr : g_img + g_hdr->machHeader; } static SV i64 m_image_slide(u32) { return (i64)(g_img + g_hdr->machHeader); } static SV const char* m_image_name(u32) { return "GameAssembly.dylib"; }
static SV void* m_getsect(const u8* mh, const char* seg, const char* sect) {
  u32 n = *(u32*)(mh + 16); const u8* p = mh + 32;
  for (; n--; p += *(u32*)(p + 4)) if (*(u32*)p == 0x19 && !strncmp((char*)p + 8, seg, 16)) { u32 k = *(u32*)(p + 64); for (const u8* s = p + 72; k--; s += 80) if (!strncmp((char*)s, sect, 16)) return (void*)s; }
  return nullptr;
}
static SV int m_zero() { return 0; } static SV int m_notty() { return fail(25); }
static std::string base(const char* p) { const char* s = strrchr(p, '/'); std::string b = s ? s + 1 : p; size_t d = b.find('.'); return d == b.npos ? b : b.substr(0, d); }
static SV void* m_dlopen(const char* p, int) { if (!p) return (void*)1; std::string b = base(p); for (const char* k : {"HLMacCore", "macOSControllerPlugin", "FairPlayWrapper", "__Internal", "CoreFoundation", "CFNetwork", "libc", "libSystem", "MonoPosixHelper"}) if (b == k) return (void*)1; rt_log("dlopen(%s) -> not available", p); return nullptr; }
static SV void* m_dlsym(void*, const char* n) { std::string s = std::string("_") + n; void* r = rt_find(s.c_str()); if (!r) r = img_export(s.c_str()); if (!r) rt_log("dlsym(%s) -> not available", n); return r; } static SV int m_dlclose(void*) { return 0; }

// ---------------------------------------------------------------- first needed by version 1.3.0
struct Sincos { double s, c; }; struct Sincosf { float s, c; };
static SV Sincos m_sincos(double x) { return {sin(x), cos(x)}; } static SV Sincosf m_sincosf(float x) { return {sinf(x), cosf(x)}; }
static SV float m_exp10f(float x) { return powf(10.f, x); } static SV double m_atan(double x) { return atan(x); } static SV float m_atanf(float x) { return atanf(x); }
static void* g_stderr = &g_stderr;                             // a FILE* that is only ever passed back to vfprintf
static SV int m_vfprintf(void*, const char* f, SvVa* v) { char b[2048]; int n = m_vsnprintf(b, sizeof b, f, v); if (n > 0) rt_log("stderr: %s", b); return n; }
static SV int m_fd_check() { return 1; }
static SV void* m_sem_create(intptr_t n) { return CreateSemaphoreW(nullptr, (LONG)n, LONG_MAX, nullptr); }
static SV intptr_t m_sem_signal(void* s) { LONG old = 1; ReleaseSemaphore(s, 1, &old); return old == 0; }
static SV intptr_t m_sem_wait(void* s, u64 t) {                // 0: do not wait, ~0: no limit, otherwise a time in nanoseconds of mach_absolute_time
  DWORD ms = INFINITE; if (t != ~0ull) { u64 now = m_mach_absolute_time(); ms = t <= now ? 0 : (DWORD)((t - now + 999999) / 1000000); }
  return WaitForSingleObject(s, ms) == WAIT_OBJECT_0 ? 0 : 49;
}
static SV void m_sem_free(void* s) { CloseHandle(s); }

#define E(n, f) {n, (void*)f}
#define MF(n) {"_" #n, (void*)m_##n}
const Sym g_libc[] = {
  E("___sincos_stret", m_sincos), E("___sincosf_stret", m_sincosf), E("___exp10f", m_exp10f), MF(atan), MF(atanf), E("___stderrp", &g_stderr), MF(vfprintf), E("___darwin_check_fd_set_overflow", m_fd_check),
  E("_dispatch_semaphore_create", m_sem_create), E("_dispatch_semaphore_signal", m_sem_signal), E("_dispatch_semaphore_wait", m_sem_wait), E("_dispatch_release", m_sem_free),
  MF(acos), MF(ceil), MF(cos), MF(exp), MF(floor), MF(log), MF(log10), MF(logb), MF(sin), MF(tan), MF(acosf), MF(ceilf), MF(cosf), MF(exp2f), MF(expf), MF(floorf), MF(log10f), MF(logf), MF(sinf), MF(tanf), MF(atan2), MF(atan2f), MF(fmod), MF(fmodf), MF(pow), MF(powf), MF(hypot), MF(modf), MF(scalbn), MF(difftime), MF(div),
  MF(malloc), MF(calloc), MF(free), MF(realloc), MF(posix_memalign), MF(memcpy), E("_memmove", m_memcpy), MF(memset), E("___bzero", m_bzero), MF(memcmp), MF(memchr), E("___memmove_chk", m_memmove_chk), E("___memset_chk", m_memset_chk), MF(memset_pattern16),
  MF(strchr), MF(strrchr), MF(strcmp), MF(strncmp), MF(strcpy), MF(strncpy), MF(strlcpy), MF(strlen), MF(strstr), MF(strtol), MF(strtoul), MF(atoi), MF(atol), MF(bsearch), E("__DefaultRuneLocale", &g_rune), E("___maskrune", m_maskrune), E("___tolower", m_tolower),
  MF(vsnprintf), E("___vsnprintf_chk", m_vsnprintf_chk), MF(sprintf), MF(snprintf), E("__setjmp", m_setjmp), E("___error", m_error),
  MF(getenv), MF(setenv), MF(unsetenv), E("__NSGetEnviron", m_NSGetEnviron), E("__NSGetExecutablePath", m_NSGetExecutablePath), MF(abort), MF(exit), MF(atexit), E("___cxa_atexit", m_zero), E("_pthread_atfork", m_zero), E("___assert_rtn", m_assert), MF(getpid), MF(getpagesize), MF(gethostname), MF(getdomainname), MF(uname), MF(proc_name), MF(sysconf), MF(sysctl), MF(getrlimit), MF(getrusage), MF(sigaction), MF(signal), MF(setlocale), MF(newlocale), MF(freelocale), MF(backtrace), E("___stack_chk_fail", m_stack_chk_fail), E("___stack_chk_guard", &g_guard),
  MF(gmtime), MF(localtime), MF(mktime), MF(strftime), MF(time), MF(clock), MF(gettimeofday), MF(mach_absolute_time), MF(mach_timebase_info), MF(nanosleep), MF(sched_yield), MF(mmap), MF(munmap), MF(mprotect),
  E("_stat$INODE64", m_stat), E("_lstat$INODE64", m_stat), E("_fstat$INODE64", m_fstat), MF(open), MF(close), MF(read), MF(write), MF(lseek), MF(ftruncate), MF(dup), MF(dup2), MF(pipe), MF(fcntl), MF(ioctl), MF(isatty), MF(access), MF(mkdir), MF(rmdir), MF(unlink), MF(getcwd), MF(readlink), E("_opendir$INODE64", m_opendir), E("_readdir$INODE64", m_readdir), MF(closedir), MF(fopen), MF(fclose), MF(fflush), MF(fread), MF(fwrite), MF(fseeko), MF(ftello),
  E("_tcflush", m_zero), E("_tcgetattr", m_notty), E("_tcsetattr", m_notty),
  MF(pthread_self), MF(pthread_create), MF(pthread_detach), MF(pthread_equal), E("_pthread_get_stackaddr_np", m_stackaddr), E("_pthread_setname_np", m_setname), E("_pthread_setcancelstate", m_zero), E("_pthread_attr_init", m_zero), E("_pthread_attr_destroy", m_zero), E("_pthread_key_create", m_key_create), E("_pthread_key_delete", m_key_delete), E("_pthread_getspecific", m_getspecific), E("_pthread_setspecific", m_setspecific),
  E("_pthread_mutexattr_init", m_mutexattr_init), E("_pthread_mutexattr_destroy", m_zero), E("_pthread_mutexattr_settype", m_mutexattr_settype), E("_pthread_mutex_init", m_mutex_init), E("_pthread_mutex_destroy", m_zero), E("_pthread_mutex_lock", m_mutex_lock), E("_pthread_mutex_unlock", m_mutex_unlock), E("_pthread_cond_init", m_cond_init), E("_pthread_cond_destroy", m_zero), E("_pthread_cond_signal", m_cond_signal), E("_pthread_cond_broadcast", m_cond_broadcast), E("_pthread_cond_wait", m_cond_wait), E("_pthread_cond_timedwait", m_cond_timedwait), E("_pthread_cond_timedwait_relative_np", m_cond_timedwait_rel),
  E("_pthread_rwlock_init", m_rw_init), E("_pthread_rwlock_destroy", m_zero), E("_pthread_rwlock_rdlock", m_rw_rd), E("_pthread_rwlock_wrlock", m_rw_wr), E("_pthread_rwlock_unlock", m_rw_un), E("_mach_task_self_", &g_task), MF(mach_thread_self), E("_mach_port_deallocate", m_zero), MF(thread_suspend), MF(thread_resume), MF(thread_get_state),
  E("__dyld_image_count", m_image_count), E("__dyld_get_image_header", m_image_header), E("__dyld_get_image_vmaddr_slide", m_image_slide), E("__dyld_get_image_name", m_image_name), E("_getsectbynamefromheader_64", m_getsect), MF(dlopen), MF(dlsym), MF(dlclose), {nullptr, nullptr}};
