// Image loader for the recompiled GameAssembly: binds imports, runs C++ initialisers, path translation, logging, crash reports.
#include "rt.h"
#include <atomic>
#include <mutex>
#include <vector>
#include <unordered_map>
u8* g_img; ImgHeader* g_hdr; static HMODULE g_self; static HANDLE g_log = INVALID_HANDLE_VALUE;
std::string rt_utf8(const wchar_t* w) { int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr); std::string s(n ? n - 1 : 0, 0); if (n) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr); return s; }
std::wstring rt_wide(const char* s) { int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0); std::wstring w(n ? n - 1 : 0, 0); if (n) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n); return w; }
void rt_log(const char* f, ...) {
  char b[2048]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b - 2, f, a); va_end(a); if (n < 0) return; if (n > (int)sizeof b - 3) n = sizeof b - 3; b[n++] = '\r'; b[n++] = '\n';
  if (g_log == INVALID_HANDLE_VALUE) { wchar_t p[1024]; GetModuleFileNameW(g_self, p, 1024); *(wcsrchr(p, L'\\') + 1) = 0; wcscat(p, L"runtime.log"); g_log = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, 0, nullptr); }
  DWORD w; WriteFile(g_log, b, n, &w, nullptr);
}
std::wstring rt_wpath(const char* p) {
  std::string s = p ? p : ""; for (size_t i = s.size(); i-- > 1;) if (s[i] == ':' && isalpha((u8)s[i - 1]) && (i == 1 || s[i - 2] == '/' || s[i - 2] == '\\')) { s = s.substr(i - 1); break; }  // "/cwd/C:/x" -> "C:/x"
  if (s == "/") s = "C:/"; if (s.size() == 2 && s[1] == ':') s += '/'; if (s == "/dev/null") s = "NUL";
  if (s == "/etc/localtime" || s.rfind("/usr/share/zoneinfo/", 0) == 0) {
    static std::wstring tz; static std::once_flag o; std::call_once(o, [] { wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t); tz = std::wstring(t) + L"ccr_localtime.tzif"; HANDLE h = CreateFileW(tz.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD w; WriteFile(h, rt_tzif().data(), (DWORD)rt_tzif().size(), &w, nullptr); CloseHandle(h); });
    if (s == "/etc/localtime" || s == "/usr/share/zoneinfo/" + rt_tzname()) return tz;
  }
  std::wstring w = rt_wide(s.c_str()); for (wchar_t& c : w) if (c == L'/') c = L'\\'; while (w.size() > 3 && w.back() == L'\\') w.pop_back(); return w;
}
// ---------------------------------------------------------------- local time zone as TZif
const std::string& rt_tzname() {
  static std::string n = [] { std::string r = "Local"; if (HMODULE h = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) { if (auto f = (int (*)(wchar_t*, int, int*))(void*)GetProcAddress(h, "ucal_getDefaultTimeZone")) { wchar_t b[128] = L""; int e = 0; f(b, 128, &e); if (e <= 0 && b[0]) r = rt_utf8(b); } } return r; }(); return n;
}
static i64 when(const SYSTEMTIME& s, int y, int offMin) { // Windows day-in-month rule -> UTC seconds
  auto days = [](int Y, int M, int D) { Y -= M <= 2; i64 e = (Y >= 0 ? Y : Y - 399) / 400; unsigned yo = Y - e * 400, dy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1, de = yo * 365 + yo / 4 - yo / 100 + dy; return e * 146097 + (i64)de - 719468; };
  i64 d; if (s.wYear) d = days(y, s.wMonth, s.wDay); else { d = days(y, s.wMonth, 1); int wd = (int)((d + 4) % 7); d += (s.wDayOfWeek - wd + 7) % 7 + 7 * (s.wDay - 1); i64 e = s.wMonth == 12 ? days(y + 1, 1, 1) : days(y, s.wMonth + 1, 1); while (d >= e) d -= 7; }
  return d * 86400 + s.wHour * 3600 + s.wMinute * 60 + s.wSecond + offMin * 60;
}
const std::string& rt_tzif() {
  static std::string z = [] {
    DYNAMIC_TIME_ZONE_INFORMATION dz; GetDynamicTimeZoneInformation(&dz); struct Tr { i64 t; int off; bool dst; }; std::vector<Tr> tr; std::vector<std::pair<int, bool>> ty; TIME_ZONE_INFORMATION y0; GetTimeZoneInformationForYear(1971, &dz, &y0); ty.push_back({-(y0.Bias + y0.StandardBias) * 60, false});
    for (int y = 1971; y < 2038; y++) { TIME_ZONE_INFORMATION t; if (!GetTimeZoneInformationForYear((USHORT)y, &dz, &t) || !t.DaylightDate.wMonth) continue; int so = t.Bias + t.StandardBias, d = t.Bias + t.DaylightBias; Tr a{when(t.DaylightDate, y, so), -d * 60, true}, b{when(t.StandardDate, y, d), -so * 60, false}; if (a.t < b.t) { tr.push_back(a); tr.push_back(b); } else { tr.push_back(b); tr.push_back(a); } }
    auto idx = [&](int o, bool d) { for (size_t i = 0; i < ty.size(); i++) if (ty[i].first == o && ty[i].second == d) return (int)i; ty.push_back({o, d}); return (int)ty.size() - 1; }; std::string ix; for (auto& t : tr) ix += (char)idx(t.off, t.dst);
    std::string out; auto be = [&](i64 v, int n) { for (int i = n - 1; i >= 0; i--) out += (char)(v >> (8 * i)); };
    for (int w : {4, 8}) { out += "TZif2"; out.append(15, 0); be(0, 4); be(0, 4); be(0, 4); be(tr.size(), 4); be(ty.size(), 4); be(8, 4); for (auto& t : tr) be(t.t, w); out += ix; for (auto& t : ty) { be(t.first, 4); out += (char)t.second; out += (char)(t.second ? 4 : 0); } out.append("STD\0DST\0", 8); }
    return out + "\n\n"; }(); return z;
}
// ---------------------------------------------------------------- symbols
static std::unordered_map<std::string, void*> g_syms, g_exp;
void* rt_find(const char* n) { auto i = g_syms.find(n); return i == g_syms.end() ? nullptr : i->second; } void* img_export(const char* n) { auto i = g_exp.find(n); return i == g_exp.end() ? nullptr : i->second; }
static SV void missing(const char* n) { rt_log("FATAL: game called unimplemented macOS function %s", n); RaiseException(0xE0434353, EXCEPTION_NONCONTINUABLE, 0, nullptr); }
static void* trap(const char* n) { static u8* p, *e; if (p == e) { p = (u8*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); e = p + 4096 / 32 * 32; } u8* t = p; p += 32; t[0] = 0x48; t[1] = 0xBF; *(const char**)(t + 2) = n; t[10] = 0x48; t[11] = 0xB8; *(void**)(t + 12) = (void*)missing; t[20] = 0xFF; t[21] = 0xE0; return t; }
void rt_prestack() { static thread_local bool done; if (done) return; done = true; ULONG_PTR lo, hi; GetCurrentThreadStackLimits(&lo, &hi); volatile char* p = (volatile char*)__builtin_frame_address(0); for (p -= 4096; (ULONG_PTR)p > lo + 0x8000; p -= 4096) { MEMORY_BASIC_INFORMATION m; (void)*p; if ((ULONG_PTR)p % (1 << 20) < 4096 && !VirtualQuery((void*)p, &m, sizeof m)) break; } }
// ---------------------------------------------------------------- crash report
static void where(char* o, size_t n, u64 a) { HMODULE m = nullptr; wchar_t w[512]; GetModuleHandleExW(6, (LPCWSTR)a, &m); if (!m) { snprintf(o, n, "%llx", a); return; } GetModuleFileNameW(m, w, 512); std::string s = rt_utf8(wcsrchr(w, L'\\') + 1); if ((u8*)m == g_img) snprintf(o, n, "mac:%#llx", a - (u64)m - g_hdr->machHeader); else snprintf(o, n, "%s+%#llx", s.c_str(), a - (u64)m); }
static LONG CALLBACK veh(EXCEPTION_POINTERS* e) {
  DWORD c = e->ExceptionRecord->ExceptionCode; static std::atomic<int> n; if ((c != EXCEPTION_ACCESS_VIOLATION && c != EXCEPTION_ILLEGAL_INSTRUCTION && c != EXCEPTION_STACK_OVERFLOW && c != EXCEPTION_INT_DIVIDE_BY_ZERO && c != 0xE0434352 && c != 0xE0434353) || n++ > 5) return EXCEPTION_CONTINUE_SEARCH;
  char b[600]; CONTEXT x = *e->ContextRecord; where(b, sizeof b, x.Rip); rt_log("EXCEPTION %08lx at %s  addr=%llx thread=%lu", c, b, e->ExceptionRecord->NumberParameters > 1 ? (u64)e->ExceptionRecord->ExceptionInformation[1] : 0, GetCurrentThreadId());
  rt_log("rax=%llx rbx=%llx rcx=%llx rdx=%llx rsi=%llx rdi=%llx rbp=%llx rsp=%llx r8=%llx r9=%llx r12=%llx r14=%llx r15=%llx", x.Rax, x.Rbx, x.Rcx, x.Rdx, x.Rsi, x.Rdi, x.Rbp, x.Rsp, x.R8, x.R9, x.R12, x.R14, x.R15);
  for (int i = 0; i < 48 && x.Rip; i++) { DWORD64 base; auto* rf = RtlLookupFunctionEntry(x.Rip, &base, nullptr); if (!rf) { if (IsBadReadPtr((void*)x.Rsp, 8)) break; x.Rip = *(u64*)x.Rsp; x.Rsp += 8; } else { void* h; u64 f; RtlVirtualUnwind(0, base, x.Rip, rf, &x, &h, &f, nullptr); } where(b, sizeof b, x.Rip); rt_log("  #%d %s", i, b); }
  return EXCEPTION_CONTINUE_SEARCH;
}
extern "C" __declspec(dllexport) BOOL ccr_image_main(HMODULE h, DWORD reason, void* resv, ImgHeader* hd) {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;
  g_img = (u8*)h; g_hdr = hd; AddVectoredExceptionHandler(1, veh); rt_log("ChuChu Rocket! Universe runtime: image at %p, %u imports", h, hd->nbinds);
  for (const Sym* t : {g_libc, g_cxx, g_plugins, g_net}) for (; t->name; t++) g_syms[t->name] = t->addr;
  const char* st = (char*)g_img + hd->strs; auto* ex = (ImgExport*)(g_img + hd->exports); for (u32 i = 0; i < hd->nexports; i++) g_exp[st + ex[i].name] = g_img + ex[i].rva;
  auto* b = (ImgBind*)(g_img + hd->binds); int miss = 0;
  for (u32 i = 0; i < hd->nbinds; i++) { const char* n = st + b[i].name; void* p = rt_find(n); if (!p) p = img_export(n); if (!p) { rt_log("missing import %s", n); miss++; p = trap(n); } *(u64*)(g_img + b[i].slot) = (u64)p + b[i].addend; }
  rt_prestack(); typedef SV void (*Init)(int, char**, char**, char**, void*); auto* in = (Init*)(g_img + hd->init); for (u32 i = 0; i < hd->ninit; i++) in[i](0, nullptr, nullptr, nullptr, nullptr);
  rt_log("initialised: %u static constructors, %d missing imports", hd->ninit, miss); return TRUE;
}
extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD r, void*) { if (r == DLL_PROCESS_ATTACH) g_self = h; return TRUE; }
