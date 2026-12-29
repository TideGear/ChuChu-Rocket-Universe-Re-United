#include "rt_android.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <new>
#include <semaphore.h>
#include <stdexcept>
#include <stdlib.h>
#include <string.h>
#include <typeinfo>

// External C++ ABI / unwind symbols provided by statically linked libc++abi / libunwind.
extern "C" {
void* __cxa_allocate_exception(size_t) noexcept;
void __cxa_free_exception(void*) noexcept;
void __cxa_throw(void*, std::type_info*, void (*)(void*)) __attribute__((noreturn));
void* __cxa_begin_catch(void*) noexcept;
void __cxa_end_catch();
void __cxa_rethrow() __attribute__((noreturn));
void __cxa_call_unexpected(void*) __attribute__((noreturn));
int __cxa_guard_acquire(uint64_t*);
void __cxa_guard_release(uint64_t*) noexcept;
void __cxa_guard_abort(uint64_t*) noexcept;
int __cxa_atexit(void (*)(void*), void*, void*);
void __cxa_pure_virtual();
void _Unwind_Resume(void*) __attribute__((noreturn));
int __gxx_personality_v0(int, int, uint64_t, void*, void*);

extern void* _ZTVN10__cxxabiv117__class_type_infoE[];
extern void* _ZTVN10__cxxabiv120__si_class_type_infoE[];
extern void* _ZTVN10__cxxabiv121__vmi_class_type_infoE[];
extern void* _ZTVSt12length_error[];
extern void* _ZTISt12length_error[];
extern void* _ZTISt8bad_cast[];
}

// -----------------------------------------------------------------------------
// Apple ARM64 libc++ std::__1::basic_string<char> (_LIBCPP_ABI_ALTERNATE_STRING_LAYOUT)
// Verified in UnityFramework at 0xb6118c (ldrsb w8, [x26, #0x17]; cmp w8, #0; csel lt):
//   Short: char data[23]; uint8_t size;   (bit 7 of byte 23 == 0)
//   Long:  char* data; size_t size; size_t cap_msb; (bit 63 == 1)
// -----------------------------------------------------------------------------
struct DarwinString {
  static constexpr size_t kLongFlag = size_t{1} << 63;
  static constexpr size_t kShortCap = 22;

  union {
    struct {
      char* data;
      size_t size;
      size_t cap;
    } l;
    struct {
      char data[23];
      uint8_t size;
    } s;
  } u;

  bool is_long() const { return (u.s.size & 0x80u) != 0; }
  const char* c_str() const { return is_long() ? u.l.data : u.s.data; }
  char* mut_data() { return is_long() ? u.l.data : u.s.data; }
  size_t size() const { return is_long() ? u.l.size : static_cast<size_t>(u.s.size); }
  size_t cap() const { return is_long() ? (u.l.cap & ~kLongFlag) - 1 : kShortCap; }

  void set_short(size_t n) {
    u.s.size = static_cast<uint8_t>(n);
    u.s.data[n] = '\0';
  }
  void set_long(char* p, size_t n, size_t alloc_cap) {
    u.l.data = p;
    u.l.size = n;
    u.l.cap = alloc_cap | kLongFlag;
    p[n] = '\0';
  }
  void init_empty() {
    memset(this, 0, sizeof(*this));
  }
  void destroy() {
    if (is_long()) free(u.l.data);
  }
  void ensure_cap(size_t need) {
    if (need <= cap()) return;
    size_t old_sz = size();
    size_t old_cap = cap();
    size_t alloc = std::max(need + 1, (old_cap + 1) * 2);
    alloc = (alloc + 15) & ~size_t{15};
    if (alloc < 32) alloc = 32;
    char* np = static_cast<char*>(malloc(alloc));
    if (!np) abort();
    memcpy(np, c_str(), old_sz);
    np[old_sz] = '\0';
    destroy();
    set_long(np, old_sz, alloc);
  }
  void assign_buf(const char* src, size_t n) {
    if (n <= kShortCap) {
      char tmp[23];
      if (n) memcpy(tmp, src, n);
      destroy();
      if (n) memcpy(u.s.data, tmp, n);
      set_short(n);
      return;
    }
    if (is_long() && (u.l.cap & ~kLongFlag) > n && (src < u.l.data || src >= u.l.data + (u.l.cap & ~kLongFlag))) {
      memmove(u.l.data, src, n);
      u.l.size = n;
      u.l.data[n] = '\0';
      return;
    }
    size_t alloc = (n + 1 + 15) & ~size_t{15};
    char* np = static_cast<char*>(malloc(alloc));
    if (!np) abort();
    memcpy(np, src, n);
    np[n] = '\0';
    destroy();
    set_long(np, n, alloc);
  }
  void append_buf(const char* src, size_t n) {
    if (n == 0) return;
    size_t old_sz = size();
    if (src >= c_str() && src < c_str() + old_sz) {
      size_t off = static_cast<size_t>(src - c_str());
      ensure_cap(old_sz + n);
      src = c_str() + off;
    } else {
      ensure_cap(old_sz + n);
    }
    char* dst = mut_data();
    memcpy(dst + old_sz, src, n);
    if (is_long()) {
      u.l.size = old_sz + n;
      dst[old_sz + n] = '\0';
    } else {
      set_short(old_sz + n);
    }
  }
  void append_ch(size_t n, char ch) {
    if (n == 0) return;
    size_t old_sz = size();
    ensure_cap(old_sz + n);
    char* dst = mut_data();
    memset(dst + old_sz, static_cast<unsigned char>(ch), n);
    if (is_long()) {
      u.l.size = old_sz + n;
      dst[old_sz + n] = '\0';
    } else {
      set_short(old_sz + n);
    }
  }
};
static_assert(sizeof(DarwinString) == 24, "DarwinString must be 24 bytes");

static constexpr size_t kNpos = std::numeric_limits<size_t>::max();

static DarwinString* ds_ctor_copy(DarwinString* s, const DarwinString* o) {
  s->init_empty();
  s->assign_buf(o->c_str(), o->size());
  return s;
}
static DarwinString* ds_ctor_sub(DarwinString* s, const DarwinString* o, size_t pos, size_t n, const void*) {
  s->init_empty();
  size_t osz = o->size();
  if (pos > osz) throw std::out_of_range("basic_string");
  size_t cnt = std::min(n, osz - pos);
  s->assign_buf(o->c_str() + pos, cnt);
  return s;
}
static DarwinString* ds_dtor(DarwinString* s) {
  s->destroy();
  return s;
}
static DarwinString* ds_assign_str(DarwinString* s, const DarwinString* o) {
  if (s != o) s->assign_buf(o->c_str(), o->size());
  return s;
}
static DarwinString* ds_assign_c(DarwinString* s, const char* c) {
  s->assign_buf(c, strlen(c));
  return s;
}
static DarwinString* ds_append_c(DarwinString* s, const char* c) {
  s->append_buf(c, strlen(c));
  return s;
}
static DarwinString* ds_append_cn(DarwinString* s, const char* c, size_t n) {
  s->append_buf(c, n);
  return s;
}
static DarwinString* ds_append_nc(DarwinString* s, size_t n, char ch) {
  s->append_ch(n, ch);
  return s;
}
static DarwinString* ds_insert_c(DarwinString* s, size_t pos, const char* c) {
  size_t osz = s->size();
  if (pos > osz) throw std::out_of_range("basic_string");
  size_t add = strlen(c);
  if (add == 0) return s;
  s->ensure_cap(osz + add);
  char* d = s->mut_data();
  memmove(d + pos + add, d + pos, osz - pos);
  memcpy(d + pos, c, add);
  if (s->is_long()) {
    s->u.l.size = osz + add;
    d[osz + add] = '\0';
  } else {
    s->set_short(osz + add);
  }
  return s;
}
static void ds_resize(DarwinString* s, size_t n, char ch) {
  size_t osz = s->size();
  if (n > osz) {
    s->append_ch(n - osz, ch);
  } else if (s->is_long()) {
    s->u.l.size = n;
    s->u.l.data[n] = '\0';
  } else {
    s->set_short(n);
  }
}
static void ds_reserve(DarwinString* s, size_t n) {
  s->ensure_cap(n);
}
static void ds_push(DarwinString* s, char ch) {
  s->append_buf(&ch, 1);
}
static void ds_grow_by(DarwinString* s, size_t old_cap, size_t delta, size_t old_sz,
                       size_t n_copy, size_t n_del, size_t n_add) {
  size_t cap = std::max(old_cap + delta, old_cap * 2);
  cap = cap < 31 ? 32 : ((cap + 16) & ~size_t{15});
  char* np = static_cast<char*>(malloc(cap));
  if (!np) abort();
  const char* old_p = s->c_str();
  size_t tail = (old_sz >= n_copy + n_del) ? (old_sz - n_copy - n_del) : 0;
  if (n_copy) memcpy(np, old_p, n_copy);
  if (tail) memcpy(np + n_copy + n_add, old_p + n_copy + n_del, tail);
  s->destroy();
  s->u.l.data = np;
  s->u.l.size = old_sz;
  s->u.l.cap = cap | DarwinString::kLongFlag;
}
static size_t ds_find_c(const DarwinString* s, char ch, size_t pos) {
  size_t sz = s->size();
  if (pos >= sz) return kNpos;
  const char* p = static_cast<const char*>(memchr(s->c_str() + pos, ch, sz - pos));
  return p ? static_cast<size_t>(p - s->c_str()) : kNpos;
}
static size_t ds_rfind_c(const DarwinString* s, char ch, size_t pos) {
  size_t sz = s->size();
  if (sz == 0) return kNpos;
  size_t i = std::min(pos, sz - 1);
  const char* p = s->c_str();
  while (true) {
    if (p[i] == ch) return i;
    if (i == 0) break;
    --i;
  }
  return kNpos;
}
static int ds_cmp_c(const DarwinString* s, const char* c) {
  size_t sz = s->size();
  size_t cl = strlen(c);
  int r = memcmp(s->c_str(), c, std::min(sz, cl));
  if (r != 0) return r;
  return sz < cl ? -1 : (sz > cl ? 1 : 0);
}
static int ds_cmp_sub(const DarwinString* s, size_t pos, size_t n1, const char* c, size_t n2) {
  size_t sz = s->size();
  if (pos > sz) throw std::out_of_range("basic_string");
  size_t rlen = std::min(n1, sz - pos);
  int r = memcmp(s->c_str() + pos, c, std::min(rlen, n2));
  if (r != 0) return r;
  return rlen < n2 ? -1 : (rlen > n2 ? 1 : 0);
}
static DarwinString ds_plus_cs(const char* a, const DarwinString* b) {
  DarwinString out;
  out.init_empty();
  size_t al = strlen(a);
  out.ensure_cap(al + b->size());
  out.append_buf(a, al);
  out.append_buf(b->c_str(), b->size());
  return out;
}

static void throw_vec_len() { throw std::length_error("vector"); }
static void throw_str_len() { throw std::length_error("basic_string"); }
static void throw_str_oor() { throw std::out_of_range("basic_string"); }
static std::logic_error* logic_error_ctor(std::logic_error* e, const char* m) {
  new (e) std::logic_error(m);
  return e;
}
static std::length_error* length_error_dtor(std::length_error* e) {
  e->~length_error();
  return e;
}
static void w_terminate() {
  rt_log("std::terminate called");
  if (auto e = std::current_exception()) {
    try {
      std::rethrow_exception(e);
    } catch (std::exception& x) {
      rt_log("  what: %s", x.what());
    } catch (...) {
      rt_log("  unhandled foreign exception");
    }
  }
  abort();
}
static void w_ios_stub() {
  rt_log("WARNING: iostream/locale call reached (unsupported)");
  abort();
}

static uint64_t g_dummy_facet[16];

// -----------------------------------------------------------------------------
// CoreFoundation locale / CFString shims (backed by simple UTF-8 DarwinString*)
// -----------------------------------------------------------------------------
struct FakeCFStr {
  const char* utf8;
};
static FakeCFStr g_cf_lang = {"en"};
static FakeCFStr g_cf_country = {"US"};
static FakeCFStr g_cf_id = {"en_US"};
static FakeCFStr g_key_country = {"country"};
static FakeCFStr g_key_language = {"language"};
static FakeCFStr g_key_script = {"script"};
static void* g_pk_country = &g_key_country;
static void* g_pk_language = &g_key_language;
static void* g_pk_script = &g_key_script;

static void* cf_locale_copy_current() { return &g_cf_id; }
static void* cf_locale_get_id(void*) { return &g_cf_id; }
static void* cf_locale_get_value(void*, void* k) {
  if (k == &g_key_country) return &g_cf_country;
  if (k == &g_key_language) return &g_cf_lang;
  return nullptr;
}
static void cf_release(void*) {}
static int64_t cf_str_len(void* s) {
  return s ? static_cast<int64_t>(strlen(static_cast<FakeCFStr*>(s)->utf8)) : 0;
}
static int64_t cf_str_max_bytes(int64_t len, uint32_t) { return len * 3; }
static uint8_t cf_str_get_cstr(void* s, char* buf, int64_t sz, uint32_t) {
  if (!s || !buf || sz <= 0) return 0;
  const char* p = static_cast<FakeCFStr*>(s)->utf8;
  size_t n = strlen(p);
  if (static_cast<int64_t>(n) + 1 > sz) return 0;
  memcpy(buf, p, n + 1);
  return 1;
}
static int64_t cf_str_get_bytes(void* s, int64_t loc, int64_t len, uint32_t, uint8_t, uint8_t,
                                uint8_t* buf, int64_t max_buf, int64_t* used) {
  if (!s) return 0;
  const char* p = static_cast<FakeCFStr*>(s)->utf8;
  int64_t sl = static_cast<int64_t>(strlen(p));
  int64_t avail = (loc >= sl) ? 0 : std::min(len, sl - loc);
  int64_t n = buf ? std::min(avail, max_buf) : avail;
  if (buf && n > 0) memcpy(buf, p + loc, static_cast<size_t>(n));
  if (used) *used = n;
  return n;
}

// -----------------------------------------------------------------------------
// libdispatch semaphore shim (POSIX sem_t)
// -----------------------------------------------------------------------------
static void* d_sem_create(long value) {
  auto* s = static_cast<sem_t*>(malloc(sizeof(sem_t)));
  if (!s || sem_init(s, 0, static_cast<unsigned int>(value < 0 ? 0 : value)) != 0) {
    free(s);
    return nullptr;
  }
  return s;
}
static long d_sem_signal(void* s) {
  if (!s) return 0;
  sem_post(static_cast<sem_t*>(s));
  return 1;
}
static long d_sem_wait(void* s, uint64_t timeout_ns) {
  if (!s) return -1;
  auto* sem = static_cast<sem_t*>(s);
  if (timeout_ns == ~uint64_t{0}) {
    while (sem_wait(sem) != 0) {}
    return 0;
  }
  struct timespec ts;
  ts.tv_sec = static_cast<time_t>(timeout_ns / 1000000000ULL);
  ts.tv_nsec = static_cast<long>(timeout_ns % 1000000000ULL);
  return sem_timedwait(sem, &ts) == 0 ? 0 : -1;
}
static void d_release(void* s) {
  if (!s) return;
  sem_destroy(static_cast<sem_t*>(s));
  free(s);
}

// Re-export __gxx_personality_v0 with default visibility for libil2cpp.so's .eh_frame
extern "C" __attribute__((visibility("default")))
int ccr_personality_export(int ver, int actions, uint64_t ex_class, void* ex_obj, void* ctx) {
  return __gxx_personality_v0(ver, actions, ex_class, ex_obj, ctx);
}

#define E(n, f) {n, reinterpret_cast<void*>(f)}
#define STR "__ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE"
#define CSTR "__ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE"

const CcrSym g_cxx_syms[] = {
    E("__Unwind_Resume", _Unwind_Resume),
    E("___cxa_allocate_exception", __cxa_allocate_exception),
    E("___cxa_free_exception", __cxa_free_exception),
    E("___cxa_throw", __cxa_throw),
    E("___cxa_rethrow", __cxa_rethrow),
    E("___cxa_begin_catch", __cxa_begin_catch),
    E("___cxa_end_catch", __cxa_end_catch),
    E("___cxa_call_unexpected", __cxa_call_unexpected),
    E("___cxa_guard_acquire", __cxa_guard_acquire),
    E("___cxa_guard_release", __cxa_guard_release),
    E("___cxa_guard_abort", __cxa_guard_abort),
    E("___cxa_atexit", __cxa_atexit),
    E("___cxa_pure_virtual", __cxa_pure_virtual),
    E("__ZSt9terminatev", w_terminate),
    E("__ZSt7nothrow", const_cast<std::nothrow_t*>(&std::nothrow)),
    E("__ZNSt11logic_errorC2EPKc", logic_error_ctor),
    E("__ZNSt12length_errorD1Ev", length_error_dtor),
    E("__ZTVN10__cxxabiv117__class_type_infoE", _ZTVN10__cxxabiv117__class_type_infoE),
    E("__ZTVN10__cxxabiv120__si_class_type_infoE", _ZTVN10__cxxabiv120__si_class_type_infoE),
    E("__ZTVN10__cxxabiv121__vmi_class_type_infoE", _ZTVN10__cxxabiv121__vmi_class_type_infoE),
    E("__ZTVSt12length_error", _ZTVSt12length_error),
    E("__ZTISt12length_error", _ZTISt12length_error),
    E("__ZTISt8bad_cast", _ZTISt8bad_cast),
    E(CSTR "4findEcm", ds_find_c),
    E(CSTR "5rfindEcm", ds_rfind_c),
    E(CSTR "7compareEPKc", ds_cmp_c),
    E(CSTR "7compareEmmPKcm", ds_cmp_sub),
    E("__ZNKSt3__120__vector_base_commonILb1EE20__throw_length_errorEv", throw_vec_len),
    E("__ZNKSt3__121__basic_string_commonILb1EE20__throw_length_errorEv", throw_str_len),
    E("__ZNKSt3__121__basic_string_commonILb1EE20__throw_out_of_rangeEv", throw_str_oor),
    E(STR "6appendEPKc", ds_append_c),
    E(STR "6appendEPKcm", ds_append_cn),
    E(STR "6appendEmc", ds_append_nc),
    E(STR "6assignEPKc", ds_assign_c),
    E(STR "6insertEmPKc", ds_insert_c),
    E(STR "6resizeEmc", ds_resize),
    E(STR "7reserveEm", ds_reserve),
    E(STR "9__grow_byEmmmmmm", ds_grow_by),
    E(STR "9push_backEc", ds_push),
    E(STR "C1ERKS5_", ds_ctor_copy),
    E(STR "C1ERKS5_mmRKS4_", ds_ctor_sub),
    E(STR "D1Ev", ds_dtor),
    E(STR "aSERKS5_", ds_assign_str),
    E("__ZNSt3__1plIcNS_11char_traitsIcEENS_9allocatorIcEEEENS_12basic_stringIT_T0_T1_EEPKS6_RKS9_", ds_plus_cs),
    E("__ZNKSt3__16locale9has_facetERNS0_2idE", w_ios_stub),
    E("__ZNKSt3__16locale9use_facetERNS0_2idE", w_ios_stub),
    E("__ZNKSt3__18ios_base6getlocEv", w_ios_stub),
    E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3_", w_ios_stub),
    E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev", w_ios_stub),
    E("__ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEy", w_ios_stub),
    E("__ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED2Ev", w_ios_stub),
    E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev", w_ios_stub),
    E("__ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev", w_ios_stub),
    E("__ZNSt3__16localeC1ERKS0_", w_ios_stub),
    E("__ZNSt3__16localeD1Ev", w_ios_stub),
    E("__ZNSt3__18ios_base33__set_badbit_and_consider_rethrowEv", w_ios_stub),
    E("__ZNSt3__18ios_base4initEPv", w_ios_stub),
    E("__ZNSt3__18ios_base5clearEj", w_ios_stub),
    E("__ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev", w_ios_stub),
    E("__ZNSt3__15ctypeIcE2idE", g_dummy_facet),
    E("__ZNSt3__17codecvtIcc11__mbstate_tE2idE", g_dummy_facet),
    E("_CFLocaleCopyCurrent", cf_locale_copy_current),
    E("_CFLocaleGetIdentifier", cf_locale_get_id),
    E("_CFLocaleGetValue", cf_locale_get_value),
    E("_CFRelease", cf_release),
    E("_CFStringGetLength", cf_str_len),
    E("_CFStringGetMaximumSizeForEncoding", cf_str_max_bytes),
    E("_CFStringGetCString", cf_str_get_cstr),
    E("_CFStringGetBytes", cf_str_get_bytes),
    E("_kCFLocaleCountryCode", &g_pk_country),
    E("_kCFLocaleLanguageCode", &g_pk_language),
    E("_kCFLocaleScriptCode", &g_pk_script),
    E("_dispatch_semaphore_create", d_sem_create),
    E("_dispatch_semaphore_signal", d_sem_signal),
    E("_dispatch_semaphore_wait", d_sem_wait),
    E("_dispatch_release", d_release),
    {nullptr, nullptr},
};
