// C++ ABI, libc++, CoreFoundation and the few Objective-C calls used by the il2cpp runtime.
#include "rt.h"
#include <exception>
#include <stdexcept>
#include <typeinfo>
#include <vector>
#include <winnls.h>
#include <timezoneapi.h>
extern "C" {
  void* __cxa_allocate_exception(size_t) noexcept; void __cxa_free_exception(void*) noexcept; void __cxa_throw(void*, std::type_info*, void (*)(void*)) __attribute__((noreturn));
  void* __cxa_begin_catch(void*) noexcept; void __cxa_end_catch(); void __cxa_rethrow() __attribute__((noreturn)); void __cxa_call_unexpected(void*) __attribute__((noreturn));
  int __cxa_guard_acquire(u64*); void __cxa_guard_release(u64*) noexcept; void __cxa_guard_abort(u64*) noexcept; void _Unwind_Resume(void*) __attribute__((noreturn));
  EXCEPTION_DISPOSITION __gxx_personality_seh0(PEXCEPTION_RECORD, void*, PCONTEXT, PDISPATCHER_CONTEXT);
  extern void *_ZTVN10__cxxabiv117__class_type_infoE[], *_ZTVN10__cxxabiv120__si_class_type_infoE[], *_ZTVN10__cxxabiv121__vmi_class_type_infoE[], *_ZTVN10__cxxabiv116__enum_type_infoE[];
  extern void *_ZTVSt12length_error[], *_ZTISt12length_error[], *_ZTISt8bad_cast[];
}
// Personality for recompiled functions: handler data holds the RVA of the original Itanium LSDA.
extern "C" __declspec(dllexport) EXCEPTION_DISPOSITION ccr_personality(PEXCEPTION_RECORD r, void* f, PCONTEXT c, PDISPATCHER_CONTEXT d) {
  void* hd = d->HandlerData; d->HandlerData = (void*)(d->ImageBase + *(u32*)hd);
  auto v = __gxx_personality_seh0(r, f, c, d); d->HandlerData = hd; return v;
}
static SV void* w_alloc(size_t n) { return __cxa_allocate_exception(n); } static SV void w_free(void* p) { __cxa_free_exception(p); }
static SV void sv_length_error_dtor(std::length_error* e) { e->~length_error(); }
// CCR_TRACE=1 logs every exception the game's managed code throws, also the ones it catches and hides
static void trace_throw(void* p, std::type_info* t) {
  static const bool on = getenv("CCR_TRACE") != nullptr; if (!on || !t || !strstr(t->name(), "Il2CppExceptionWrapper")) return;
  char m[1024] = ""; ((SV void (*)(void*, char*, int))img_export("_il2cpp_format_exception"))(*(void**)p, m, sizeof m); void* f[24]; int n = CaptureStackBackTrace(1, 24, f, nullptr); std::string at;
  for (int i = 0; i < n; i++) if (i64 o = (u8*)f[i] - (g_img + g_hdr->machHeader); o > 0 && o < 0x2000000) { char h[16]; snprintf(h, sizeof h, " %llx", (long long)o); at += h; }
  rt_log("thrown: %s at%s", m, at.c_str());
}
static SV __attribute__((noreturn)) void w_throw(void* p, std::type_info* t, void* d) { trace_throw(p, t); __cxa_throw(p, t, d == (void*)sv_length_error_dtor ? (void (*)(void*))[](void* e) { ((std::length_error*)e)->~length_error(); } : nullptr); }
static SV void* w_begin(void* p) { return __cxa_begin_catch(p); } static SV void w_end() { __cxa_end_catch(); } static SV void w_rethrow() { __cxa_rethrow(); } static SV void w_unexpected(void* p) { __cxa_call_unexpected(p); }
static SV int w_ga(u64* g) { return __cxa_guard_acquire(g); } static SV void w_gr(u64* g) { __cxa_guard_release(g); } static SV void w_gb(u64* g) { __cxa_guard_abort(g); }
static SV void w_resume(void* p) { _Unwind_Resume(p); } static SV void w_pure() { rt_log("pure virtual call"); abort(); }
static SV void w_terminate() { rt_log("std::terminate called"); if (auto e = std::current_exception()) { try { std::rethrow_exception(e); } catch (std::exception& x) { rt_log("  what: %s", x.what()); } catch (...) { rt_log("  unhandled managed or foreign exception"); } } abort(); }
static SV bool w_uncaught() { return std::uncaught_exceptions() > 0; }
static SV void w_stub_personality() { abort(); }
static SV void* w_new(size_t n) { return malloc(n ? n : 1); } static SV void w_del(void* p) { free(p); }
static SV void w_logic(std::logic_error* e, const char* m) { new (e) std::logic_error(m); } static SV void w_bc(std::bad_cast* e) { new (e) std::bad_cast(); } static SV void w_bd(std::bad_cast* e) { e->~bad_cast(); }
// std::string has the same (v1, little-endian) layout in Apple's libc++ and in this toolchain's libc++.
using S = std::string; static_assert(sizeof(S) == 24);
static SV size_t s_find(const S* s, char c, size_t p) { return s->find(c, p); } static SV size_t s_rfind(const S* s, const char* t, size_t p, size_t n) { return s->rfind(t, p, n); } static SV size_t s_rfindc(const S* s, char c, size_t p) { return s->rfind(c, p); }
static SV int s_cmp(const S* s, const char* t) { return s->compare(t); } static SV int s_cmpn(const S* s, size_t p, size_t n, const char* t, size_t m) { return s->compare(p, n, t, m); }
static SV void s_len() { throw std::length_error("basic_string"); } static SV void s_oor() { throw std::out_of_range("basic_string"); } static SV void v_len() { throw std::length_error("vector"); }
static SV S* s_erase(S* s, size_t p, size_t n) { return &s->erase(p, n); } static SV S* s_app(S* s, const char* t) { return &s->append(t); } static SV S* s_appn(S* s, const char* t, size_t n) { return &s->append(t, n); } static SV S* s_appc(S* s, size_t n, char c) { return &s->append(n, c); }
static SV S* s_asg(S* s, const char* t) { return &s->assign(t); } static SV void s_resize(S* s, size_t n, char c) { s->resize(n, c); } static SV void s_reserve(S* s, size_t n) { if (n > s->capacity()) s->reserve(n); } static SV void s_push(S* s, char c) { s->push_back(c); }
static SV void s_ctor(S* s, const S* o) { new (s) S(*o); } static SV void s_sub(S* s, const S* o, size_t p, size_t n, const void*) { new (s) S(*o, p, n); } static SV void s_dtor(S* s) { s->~S(); } static SV S* s_eq(S* s, const S* o) { return &(*s = *o); }
static SV S* s_plus(S* r, const char* a, const S* b) { return new (r) S(a + *b); }
static SV void s_grow(S* s, size_t old_cap, size_t delta, size_t old_sz, size_t n_copy, size_t n_del, size_t n_add) { // __grow_by: raw reallocation, caller fills the gap and fixes the size
  size_t cap = std::max(old_cap + delta, 2 * old_cap); cap = cap < 23 ? 23 : (cap + 16) & ~(size_t)15; char* p = (char*)malloc(cap); const char* o = s->data(); size_t tail = old_sz - n_del - n_copy;
  memcpy(p, o, n_copy); memcpy(p + n_copy + n_add, o + n_copy + n_del, tail); u64* r = (u64*)s; if (*(u8*)s & 1) free((void*)r[2]); r[0] = cap | 1; r[2] = (u64)p;
}
static SV void w_ios() { rt_log("iostream call reached (unsupported)"); abort(); } static u64 g_dummy[16];

// ---------------------------------------------------------------- CoreFoundation strings / locale
static std::string loc(LCTYPE t) { wchar_t b[128] = L""; wchar_t n[LOCALE_NAME_MAX_LENGTH]; GetUserDefaultLocaleName(n, LOCALE_NAME_MAX_LENGTH); GetLocaleInfoEx(n, t, b, 128); return rt_utf8(b); }
std::string rt_lang() { return loc(LOCALE_SISO639LANGNAME); } std::string rt_country() { return loc(LOCALE_SISO3166CTRYNAME); }
static std::string *cfLang, *cfCountry, *cfId; static std::string kC = "country", kL = "language", kS = "script"; static void *pC = &kC, *pL = &kL, *pS = &kS;
static SV void* cf_locale() { if (!cfId) { cfLang = new S(rt_lang()); cfCountry = new S(rt_country()); cfId = new S(*cfLang + "_" + *cfCountry); } return cfId; }
static SV void* cf_ident(void*) { return cfId; } static SV void* cf_value(void*, void* k) { return k == &kC ? cfCountry : k == &kL ? cfLang : nullptr; } static SV void cf_rel(void*) {}
static SV i64 cf_len(S* s) { return s->size(); } static SV i64 cf_max(i64 n, u32) { return n * 3; } static SV u8 cf_cstr(S* s, char* b, i64 n, u32) { if ((i64)s->size() + 1 > n) return 0; strcpy(b, s->c_str()); return 1; }
static SV i64 cf_bytes(S* s, i64 loc, i64 len, u32, u8, u8, u8* b, i64 max, i64* used) { i64 n = std::min<i64>(len, (i64)s->size() - loc); if (b) n = std::min(n, max); if (b) memcpy(b, s->data() + loc, n); if (used) *used = n; return n; }
// ---------------------------------------------------------------- Objective-C: only NSTimeZone / NSString / NSArray messages are ever sent
static u64 clsTZ[4], clsStr[4], objTZ[4], objArr[4], objData[4], objPool[4];
static SV const void* o_msg(void* self, const char* sel, const char* arg) {
  if (!self) return nullptr;
  if (!strcmp(sel, "localTimeZone")) return objTZ; if (!strcmp(sel, "knownTimeZoneNames")) return objArr; if (!strcmp(sel, "count")) return (void*)1; if (!strcmp(sel, "objectAtIndex:") || !strcmp(sel, "name")) return &rt_tzname();
  if (!strcmp(sel, "UTF8String")) return ((S*)self)->c_str(); if (!strcmp(sel, "alloc")) return self; if (!strcmp(sel, "initWithUTF8String:")) return new S(arg); if (!strcmp(sel, "initWithName:")) return objTZ;
  if (!strcmp(sel, "data")) return objData; if (!strcmp(sel, "length")) return (void*)rt_tzif().size(); if (!strcmp(sel, "bytes")) return rt_tzif().data();
  rt_log("objc_msgSend(%s) unhandled", sel); return nullptr;
}
static SV void* o_same(void* p) { return p; } static SV void* o_push() { return objPool; }
#define E(n, f) {n, (void*)f}
#define STR "__ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE"
#define CSTR "__ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE"
static SV S* s_ins(S* s, size_t p, const char* t) { return &s->insert(p, t); } static SV void w_nothing() {}
const Sym g_cxx[] = {
  // first needed by version 1.3.0. Text streams are only used in error reports that the game never makes
  E("__ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED2Ev", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev", w_ios), E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev", w_ios), E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3_", w_ios), E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev", w_ios), E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEy", w_ios), E("__ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev", w_ios), E("__ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev", w_ios), E("__ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev", w_ios), E("__ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev", w_ios),
  E("__ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE", g_dummy), E("__ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE", g_dummy), E("__ZTINSt3__114basic_iostreamIcNS_11char_traitsIcEEEE", g_dummy), E("__ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE", g_dummy),
  E(STR "6insertEmPKc", s_ins), E("__ZNSt3__15mutexD1Ev", w_nothing), E("__ZNSt3__118condition_variableD1Ev", w_nothing), E("_objc_alloc", o_same),
  E("___cxa_allocate_exception", w_alloc), E("___cxa_free_exception", w_free), E("___cxa_throw", w_throw), E("___cxa_begin_catch", w_begin), E("___cxa_end_catch", w_end), E("___cxa_rethrow", w_rethrow), E("___cxa_call_unexpected", w_unexpected), E("___cxa_guard_acquire", w_ga), E("___cxa_guard_release", w_gr), E("___cxa_guard_abort", w_gb), E("__Unwind_Resume", w_resume), E("___cxa_pure_virtual", w_pure), E("__ZSt9terminatev", w_terminate), E("__ZSt18uncaught_exceptionv", w_uncaught), E("___gxx_personality_v0", w_stub_personality),
  E("__Znwm", w_new), E("__Znam", w_new), E("__ZdlPv", w_del), E("__ZdaPv", w_del), E("__ZNSt11logic_errorC2EPKc", w_logic), E("__ZNSt12length_errorD1Ev", sv_length_error_dtor), E("__ZNSt8bad_castC1Ev", w_bc), E("__ZNSt8bad_castD1Ev", w_bd),
  E("__ZTVN10__cxxabiv117__class_type_infoE", _ZTVN10__cxxabiv117__class_type_infoE), E("__ZTVN10__cxxabiv120__si_class_type_infoE", _ZTVN10__cxxabiv120__si_class_type_infoE), E("__ZTVN10__cxxabiv121__vmi_class_type_infoE", _ZTVN10__cxxabiv121__vmi_class_type_infoE), E("__ZTVSt12length_error", _ZTVSt12length_error), E("__ZTISt12length_error", _ZTISt12length_error), E("__ZTISt8bad_cast", _ZTISt8bad_cast), E("__ZTINSt3__18ios_baseE", g_dummy),
  E(CSTR "4findEcm", s_find), E(CSTR "5rfindEPKcmm", s_rfind), E(CSTR "5rfindEcm", s_rfindc), E(CSTR "7compareEPKc", s_cmp), E(CSTR "7compareEmmPKcm", s_cmpn), E("__ZNKSt3__120__vector_base_commonILb1EE20__throw_length_errorEv", v_len), E("__ZNKSt3__121__basic_string_commonILb1EE20__throw_length_errorEv", s_len), E("__ZNKSt3__121__basic_string_commonILb1EE20__throw_out_of_rangeEv", s_oor),
  E(STR "5eraseEmm", s_erase), E(STR "6appendEPKc", s_app), E(STR "6appendEPKcm", s_appn), E(STR "6appendEmc", s_appc), E(STR "6assignEPKc", s_asg), E(STR "6resizeEmc", s_resize), E(STR "7reserveEm", s_reserve), E(STR "9__grow_byEmmmmmm", s_grow), E(STR "9push_backEc", s_push), E(STR "C1ERKS5_", s_ctor), E(STR "C1ERKS5_mmRKS4_", s_sub), E(STR "D1Ev", s_dtor), E(STR "aSERKS5_", s_eq), E("__ZNSt3__1plIcNS_11char_traitsIcEENS_9allocatorIcEEEENS_12basic_stringIT_T0_T1_EEPKS6_RKS9_", s_plus),
  E("__ZNKSt3__16locale9has_facetERNS0_2idE", w_ios), E("__ZNKSt3__16locale9use_facetERNS0_2idE", w_ios), E("__ZNKSt3__18ios_base6getlocEv", w_ios), E("__ZNSt3__15ctypeIcE2idE", g_dummy), E("__ZNSt3__16localeC1ERKS0_", w_ios), E("__ZNSt3__16localeC1Ev", w_ios), E("__ZNSt3__16localeD1Ev", w_ios), E("__ZNSt3__17codecvtIcc11__mbstate_tE2idE", g_dummy), E("__ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE", g_dummy), E("__ZNSt3__18ios_base33__set_badbit_and_consider_rethrowEv", w_ios), E("__ZNSt3__18ios_base4initEPv", w_ios), E("__ZNSt3__18ios_base5clearEj", w_ios), E("__ZNSt3__18ios_baseD2Ev", w_ios),
  E("_CFLocaleCopyCurrent", cf_locale), E("_CFLocaleGetIdentifier", cf_ident), E("_CFLocaleGetValue", cf_value), E("_CFRelease", cf_rel), E("_CFStringGetLength", cf_len), E("_CFStringGetMaximumSizeForEncoding", cf_max), E("_CFStringGetCString", cf_cstr), E("_CFStringGetBytes", cf_bytes), E("_kCFLocaleCountryCode", &pC), E("_kCFLocaleLanguageCode", &pL), E("_kCFLocaleScriptCode", &pS),
  E("_OBJC_CLASS_$_NSTimeZone", clsTZ), E("_OBJC_CLASS_$_NSString", clsStr), E("_objc_msgSend", o_msg), E("_objc_autoreleasePoolPush", o_push), E("_objc_autoreleasePoolPop", cf_rel), E("_objc_release", cf_rel), E("_objc_retainAutorelease", o_same), E("_objc_retainAutoreleasedReturnValue", o_same), {nullptr, nullptr}};
