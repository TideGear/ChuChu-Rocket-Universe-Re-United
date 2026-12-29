#include "rt_android.h"

#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include <string>
#include <unordered_map>

uint8_t* g_img_base = nullptr;
const CcrAndroidHeader* g_hdr = nullptr;

static std::unordered_map<std::string, void*> g_syms;
static std::unordered_map<std::string, void*> g_exports;
static void* (*g_orig_string_new)(const char*) = nullptr;
static std::string g_streaming_dir;

void rt_set_streaming_assets_dir(const char* dir) {
  g_streaming_dir = dir ? dir : "";
  rt_log("streamingAssetsPath override set: %s", g_streaming_dir.c_str());
}

static bool is_streaming_assets_icall(const char* name) {
  if (!name) return false;
  static constexpr const char* kTarget = "UnityEngine.Application::get_streamingAssetsPath";
  static constexpr size_t kLen = 48;
  return strncmp(name, kTarget, kLen) == 0 && (name[kLen] == '\0' || name[kLen] == '(');
}

static bool is_video_prepare_icall(const char* name) {
  if (!name) return false;
  static constexpr const char* kTarget = "UnityEngine.Video.VideoPlayer::Prepare";
  static constexpr size_t kLen = 38;
  return strncmp(name, kTarget, kLen) == 0 && (name[kLen] == '\0' || name[kLen] == '(');
}

static void* ccr_get_streaming_assets_path() {
  return rt_il2cpp_string_new(g_streaming_dir.c_str());
}

static void ccr_video_player_prepare(void* self) {
  rt_log("video: skipping incompatible HEVC splash VideoPlayer::Prepare");
  if (!g_img_base || !self) return;
  // VideoPlayer::InvokeErrorReceivedCallback_Internal(VideoPlayer source, string errorStr, MethodInfo*)
  using ErrCb = void (*)(void*, void*, void*);
  reinterpret_cast<ErrCb>(g_img_base + 0x171C22C)(self, rt_il2cpp_string_new("Android video skipped"), nullptr);
}

void rt_log(const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  __android_log_print(ANDROID_LOG_INFO, "CcrReUnited", "%s", buf);
}

void* rt_img_export(const char* name) {
  auto it = g_exports.find(name);
  return it == g_exports.end() ? nullptr : it->second;
}

void* rt_il2cpp_string_new(const char* utf8) {
  if (!g_orig_string_new) {
    g_orig_string_new = reinterpret_cast<void* (*)(const char*)>(rt_img_export("_il2cpp_string_new"));
  }
  return g_orig_string_new ? g_orig_string_new(utf8 ? utf8 : "") : nullptr;
}

void rt_il2cpp_string_to_utf8(const void* str_obj, char* out, size_t out_sz) {
  if (!out || out_sz == 0) return;
  out[0] = '\0';
  if (!str_obj) return;
  const auto* p = static_cast<const uint8_t*>(str_obj);
  int32_t len = 0;
  memcpy(&len, p + 0x10, 4);
  if (len <= 0 || len > 4096) return;
  const auto* w = reinterpret_cast<const uint16_t*>(p + 0x14);
  size_t pos = 0;
  for (int32_t i = 0; i < len && pos + 4 < out_sz; ++i) {
    uint32_t cp = w[i];
    if (cp < 0x80) {
      out[pos++] = static_cast<char>(cp);
    } else if (cp < 0x800) {
      out[pos++] = static_cast<char>(0xC0 | (cp >> 6));
      out[pos++] = static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out[pos++] = static_cast<char>(0xE0 | (cp >> 12));
      out[pos++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out[pos++] = static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  out[pos] = '\0';
}

static void __attribute__((noreturn)) ccr_missing_import(const char* name) {
  rt_log("FATAL: game called unimplemented iOS symbol: %s", name ? name : "(null)");
  abort();
}

// Allocate an ARM64 executable trampoline calling ccr_missing_import(sym_name).
// Layout (32 bytes):
//   +0x00: ldr x0,  [pc, #12]   (0x58000060)
//   +0x04: ldr x16, [pc, #16]   (0x58000090)
//   +0x08: br  x16              (0xD61F0200)
//   +0x0C: nop                  (0xD503201F)
//   +0x10: .quad sym_name
//   +0x18: .quad ccr_missing_import
static void* make_missing_trap(const char* name) {
  static uint8_t* slab = nullptr;
  static size_t used = 0;
  static constexpr size_t kSlabSize = 65536;
  static constexpr size_t kStubSize = 32;
  if (!slab || used + kStubSize > kSlabSize) {
    slab = static_cast<uint8_t*>(
        mmap(nullptr, kSlabSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (slab == MAP_FAILED) {
      slab = nullptr;
      return reinterpret_cast<void*>(ccr_missing_import);
    }
    used = 0;
  } else {
    mprotect(slab, kSlabSize, PROT_READ | PROT_WRITE);
  }
  uint8_t* stub = slab + used;
  used += kStubSize;
  uint32_t insns[4] = {0x58000080u, 0x580000A0u + 16u, 0xD61F0200u, 0xD503201Fu};
  // Verify exact PC-relative offsets:
  //   at +0x00: target +0x10 -> imm = (0x10 / 4) = 4 -> 0x58000080 | 0
  //   at +0x04: target +0x18 -> imm = (0x14 / 4) = 5 -> 0x580000A0 | 16 = 0x580000B0
  insns[0] = 0x58000080u;
  insns[1] = 0x580000B0u;
  memcpy(stub, insns, sizeof(insns));
  uint64_t p_name = reinterpret_cast<uint64_t>(name);
  uint64_t p_fn = reinterpret_cast<uint64_t>(ccr_missing_import);
  memcpy(stub + 16, &p_name, 8);
  memcpy(stub + 24, &p_fn, 8);
  __builtin___clear_cache(reinterpret_cast<char*>(stub), reinterpret_cast<char*>(stub + kStubSize));
  mprotect(slab, kSlabSize, PROT_READ | PROT_EXEC);
  return stub;
}

extern "C" {

__attribute__((visibility("default")))
void ccr_android_rt_init(void* img_base_ptr, const CcrAndroidHeader* hdr) {
  if (!hdr || hdr->magic != 0x41524343u) {
    rt_log("FATAL: bad CcrAndroidHeader magic");
    abort();
  }
  g_img_base = static_cast<uint8_t*>(img_base_ptr);
  g_hdr = hdr;
  rt_log("ccr_android_rt_init: base=%p binds=%u inits=%u exports=%u plugins=%u",
         img_base_ptr, hdr->nbinds, hdr->ninits, hdr->nexports, hdr->nplugins);

  for (const CcrSym* tbl : {g_darwin_syms, g_cxx_syms, g_net_syms}) {
    if (!tbl) continue;
    for (const CcrSym* s = tbl; s->name; ++s) {
      g_syms[s->name] = s->addr;
    }
  }

  const char* strs = reinterpret_cast<const char*>(g_img_base + hdr->strs_va);
  const auto* exps = reinterpret_cast<const CcrExport*>(g_img_base + hdr->exports_va);
  for (uint32_t i = 0; i < hdr->nexports; ++i) {
    g_exports[strs + exps[i].name_off] = g_img_base + exps[i].va;
  }

  // Install plugin/objc/FairPlay function pointers into .ccr_plugins
  rt_install_plugins(g_img_base, hdr);

  // Bind all Mach-O import slots inside __DATA_CONST / __DATA
  const auto* binds = reinterpret_cast<const CcrBind*>(g_img_base + hdr->binds_va);
  uint32_t resolved = 0;
  uint32_t missing = 0;
  for (uint32_t i = 0; i < hdr->nbinds; ++i) {
    const char* name = strs + binds[i].name_off;
    void* target = nullptr;
    auto it = g_syms.find(name);
    if (it != g_syms.end()) {
      target = it->second;
    } else {
      target = rt_img_export(name);
    }
    if (!target) {
      // Leave unused UIKit/AVFoundation/CoreText/CoreVideo string constants non-fatal
      if (strncmp(name, "_AV", 3) == 0 || strncmp(name, "_UI", 3) == 0 ||
          strncmp(name, "_NS", 3) == 0 || strncmp(name, "_OBJC_", 6) == 0 ||
          strncmp(name, "_kCT", 4) == 0 || strncmp(name, "_kCV", 4) == 0 ||
          strncmp(name, "_kCG", 4) == 0 || strncmp(name, "_kCM", 4) == 0) {
        static uint64_t s_dummy_const = 0;
        target = &s_dummy_const;
      } else {
        target = make_missing_trap(name);
        ++missing;
        if (missing <= 40) {
          rt_log("unbound import (trapped): %s", name);
        }
      }
    } else {
      ++resolved;
    }
    auto* slot = reinterpret_cast<uint64_t*>(g_img_base + binds[i].slot_va);
    *slot = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(target) + binds[i].addend);
  }
  rt_log("Mach-O binds complete: %u resolved, %u trapped", resolved, missing);

  // Run the 24 libil2cpp / Boehm GC static constructors
  using InitFn = void (*)(int, char**, char**, char**, void*);
  const auto* inits = reinterpret_cast<const uint64_t*>(g_img_base + hdr->inits_va);
  for (uint32_t i = 0; i < hdr->ninits; ++i) {
    auto fn = reinterpret_cast<InitFn>(g_img_base + inits[i]);
    fn(0, nullptr, nullptr, nullptr, nullptr);
  }
  rt_log("libil2cpp static constructors complete (%u)", hdr->ninits);
}

__attribute__((visibility("default")))
void* ccr_op_new(size_t n) {
  return malloc(n ? n : 1);
}

__attribute__((visibility("default")))
void ccr_op_delete(void* p) {
  free(p);
}

// Intercept il2cpp lifecycle calls so we can inject local GameCenter/platform icalls cleanly.
static void (*g_unity_add_icall)(const char*, void*) = nullptr;
static pthread_t g_unity_main_tid{};
static bool g_have_main_tid = false;

__attribute__((visibility("default")))
int ccr_il2cpp_init(const char* domain_name) {
  g_unity_main_tid = pthread_self();
  g_have_main_tid = true;
  rt_log("il2cpp_init(%s)", domain_name ? domain_name : "(null)");
  using Fn = int (*)(const char*);
  auto orig = reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_init);
  int rc = orig(domain_name);
  auto add_fn = reinterpret_cast<void (*)(const char*, void*)>(
      g_img_base + g_hdr->orig_il2cpp_add_internal_call);
  g_unity_add_icall = add_fn;
  if (!g_streaming_dir.empty()) {
    add_fn("UnityEngine.Application::get_streamingAssetsPath",
           reinterpret_cast<void*>(ccr_get_streaming_assets_path));
  }
  add_fn("UnityEngine.Video.VideoPlayer::Prepare",
         reinterpret_cast<void*>(ccr_video_player_prepare));
  rt_register_extra_icalls(add_fn);
  return rc;
}

__attribute__((visibility("default")))
void ccr_il2cpp_set_data_dir(const char* dir) {
  rt_log("il2cpp_set_data_dir(%s)", dir ? dir : "(null)");
  using Fn = void (*)(const char*);
  reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_set_data_dir)(dir);
}

__attribute__((visibility("default")))
void ccr_il2cpp_add_internal_call(const char* name, void* method) {
  using Fn = void (*)(const char*, void*);
  if (!g_streaming_dir.empty() && is_streaming_assets_icall(name)) {
    method = reinterpret_cast<void*>(ccr_get_streaming_assets_path);
  } else if (is_video_prepare_icall(name)) {
    method = reinterpret_cast<void*>(ccr_video_player_prepare);
  }
  reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_add_internal_call)(name, method);
}

__attribute__((visibility("default")))
void* ccr_il2cpp_resolve_icall(const char* name) {
  if (!g_streaming_dir.empty() && is_streaming_assets_icall(name)) {
    return reinterpret_cast<void*>(ccr_get_streaming_assets_path);
  }
  if (is_video_prepare_icall(name)) {
    return reinterpret_cast<void*>(ccr_video_player_prepare);
  }
  using Fn = void* (*)(const char*);
  return reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_resolve_icall)(name);
}

__attribute__((visibility("default")))
void ccr_il2cpp_shutdown() {
  rt_log("il2cpp_shutdown()");
  using Fn = void (*)();
  reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_shutdown)();
}

__attribute__((visibility("default")))
uint32_t ccr_il2cpp_method_get_param_count(const void* method) {
  if (!method) return 0;
  static auto orig = reinterpret_cast<uint32_t (*)(const void*)>(
      rt_img_export("_il2cpp_method_get_param_count"));
  return orig ? orig(method) : 0;
}

__attribute__((visibility("default")))
void* ccr_il2cpp_class_get_method_from_name(void* klass, const char* name, int args_count) {
  if (!klass) return nullptr;
  static auto orig = reinterpret_cast<void* (*)(void*, const char*, int)>(
      rt_img_export("_il2cpp_class_get_method_from_name"));
  void* res = orig ? orig(klass, name, args_count) : nullptr;
  if (!res) {
    static int s_logged = 0;
    if (s_logged < 30) {
      ++s_logged;
      rt_log("il2cpp: missing method %s (args=%d)", name ? name : "(null)", args_count);
    }
  }
  return res;
}

__attribute__((visibility("default")))
void* ccr_il2cpp_runtime_invoke(const void* method, void* obj, void** params, void** exc) {
  if (!method) {
    if (exc) *exc = nullptr;
    static int s_logged = 0;
    if (s_logged < 20) {
      ++s_logged;
      void* ret = __builtin_return_address(0);
      Dl_info di{};
      dladdr(ret, &di);
      uintptr_t off = di.dli_fbase ? (reinterpret_cast<uintptr_t>(ret) - reinterpret_cast<uintptr_t>(di.dli_fbase)) : 0;
      rt_log("il2cpp: runtime_invoke(NULL) from %s + 0x%lx", di.dli_fname ? di.dli_fname : "?",
             static_cast<unsigned long>(off));
    }
    return nullptr;
  }
  static auto orig = reinterpret_cast<void* (*)(const void*, void*, void**, void**)>(
      rt_img_export("_il2cpp_runtime_invoke"));
  void* res = orig ? orig(method, obj, params, exc) : nullptr;
  if (g_have_main_tid && (!exc || *exc == nullptr) && pthread_equal(pthread_self(), g_unity_main_tid)) {
    static uint64_t s_last_ms = 0;
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now_ms = static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
    if (now_ms - s_last_ms >= 100ULL) {
      s_last_ms = now_ms;
      rt_mp_ui_tick();
    }
  }
  return res;
}

__attribute__((visibility("default")))
void* ccr_il2cpp_runtime_invoke_convert_args(const void* method, void* obj, void** params, int param_count, void** exc) {
  if (!method) {
    if (exc) *exc = nullptr;
    static int s_logged = 0;
    if (s_logged < 20) {
      ++s_logged;
      void* ret = __builtin_return_address(0);
      Dl_info di{};
      dladdr(ret, &di);
      uintptr_t off = di.dli_fbase ? (reinterpret_cast<uintptr_t>(ret) - reinterpret_cast<uintptr_t>(di.dli_fbase)) : 0;
      rt_log("il2cpp: runtime_invoke_convert_args(NULL) from %s + 0x%lx", di.dli_fname ? di.dli_fname : "?",
             static_cast<unsigned long>(off));
    }
    return nullptr;
  }
  static auto orig = reinterpret_cast<void* (*)(const void*, void*, void**, int, void**)>(
      rt_img_export("_il2cpp_runtime_invoke_convert_args"));
  return orig ? orig(method, obj, params, param_count, exc) : nullptr;
}

}  // extern "C"
