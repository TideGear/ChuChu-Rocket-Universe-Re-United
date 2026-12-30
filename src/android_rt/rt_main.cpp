#include "rt_android.h"
#include "../achievements.h"
#include "rt_stack_args.h"

#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include <atomic>
#include <string>
#include <unordered_map>

uint8_t* g_img_base = nullptr;
const CcrAndroidHeader* g_hdr = nullptr;

static std::unordered_map<std::string, void*> g_syms;
static std::unordered_map<std::string, void*> g_exports;
static std::string g_streaming_dir;

void rt_set_streaming_assets_dir(const char* dir) {
  g_streaming_dir = dir ? dir : "";
  rt_log("streamingAssetsPath override set: %s", g_streaming_dir.c_str());
}

static std::string g_game_save_dir;                          // empty: the app's own folder
void rt_set_game_save_dir(const char* dir) {
  g_game_save_dir = dir ? dir : "";
  rt_log("persistentDataPath override set: %s", g_game_save_dir.c_str());
}
static constexpr char kSavePath[] = "UnityEngine.Application::get_persistentDataPath";
static bool is_save_path_icall(const char* name) {
  constexpr size_t n = sizeof(kSavePath) - 1;
  return name && !g_game_save_dir.empty() && strncmp(name, kSavePath, n) == 0 && (name[n] == '\0' || name[n] == '(');
}
static void* ccr_get_persistent_data_path() { return rt_il2cpp_string_new(g_game_save_dir.c_str()); }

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

// The intro. Unity's Android video player cannot show it: the shader it needs is not in the iOS game's data, and it cannot
// fall back when a decoder refuses a clip. Android's own player shows it above the game instead (IntroVideo.java), while
// SplashScreen waits for Prepare. Reporting an error afterwards makes SplashScreen move on, as it does for any clip it cannot play.
static uint32_t g_intro_player = 0;                          // GC handle of the waiting VideoPlayer
static std::atomic<bool> g_intro_done{false};
static bool g_intro_seen = false;                            // SplashScreen has stored its coroutine
void rt_intro_finished() { g_intro_done = true; }

static void intro_release(void* video_player) {
  // VideoPlayer::InvokeErrorReceivedCallback_Internal(VideoPlayer source, string errorStr, MethodInfo*)
  using ErrCb = void (*)(void*, void*, void*);
  reinterpret_cast<ErrCb>(g_img_base + 0x171C22C)(video_player, rt_il2cpp_string_new("Played by Android"), nullptr);
}

static void ccr_video_player_prepare(void* self) {
  if (!g_img_base || !self) return;
  static auto handle_new = reinterpret_cast<uint32_t (*)(void*, int)>(rt_img_export("_il2cpp_gchandle_new"));
  g_intro_done = g_intro_seen = false;
  if (!g_intro_player && handle_new && rt_intro_play()) {
    g_intro_player = handle_new(self, 0);
    return;
  }
  rt_log("video: the intro could not be started");
  intro_release(self);
}

static void intro_tick() {
  if (!g_intro_player) return;
  static auto target = reinterpret_cast<uint8_t* (*)(uint32_t)>(rt_img_export("_il2cpp_gchandle_get_target"));
  static auto handle_free = reinterpret_cast<void (*)(uint32_t)>(rt_img_export("_il2cpp_gchandle_free"));
  uint8_t* player = target(g_intro_player);
  bool waiting = player && *reinterpret_cast<void**>(player + 0x10);   // Object.m_CachedPtr: null once destroyed
  if (waiting) {
    // A tap skips the intro after the first run: SplashScreen then drops its coroutine, and nobody waits for us any more.
    auto* on_error = *reinterpret_cast<uint8_t**>(player + 0x38);      // VideoPlayer.errorReceived
    auto* splash = on_error ? *reinterpret_cast<uint8_t**>(on_error + 0x20) : nullptr;
    bool running = splash && *reinterpret_cast<void**>(splash + 0x48); // SplashScreen.m_runSplashScreenCoroutine
    // Prepare is called from the coroutine's first step, before StartCoroutine has returned the value to store.
    if (running) g_intro_seen = true;
    waiting = running || !g_intro_seen;
  }
  if (waiting && !g_intro_done) return;
  handle_free(g_intro_player);
  g_intro_player = 0;
  rt_log("intro: %s", waiting ? "finished" : "skipped");
  if (waiting) intro_release(player);
  rt_intro_stop();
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
  if (!g_game_save_dir.empty()) add_fn(kSavePath, reinterpret_cast<void*>(ccr_get_persistent_data_path));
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
  } else if (is_save_path_icall(name)) {
    method = reinterpret_cast<void*>(ccr_get_persistent_data_path);
  } else if (is_video_prepare_icall(name)) {
    method = reinterpret_cast<void*>(ccr_video_player_prepare);
  }
  static constexpr char kCanvasMode[] = "UnityEngine.Canvas::set_renderMode";
  if (name && strncmp(name, kCanvasMode, sizeof(kCanvasMode) - 1) == 0) g_canvas_set_mode = method;
  method = stack_args::wrap(name, method);
  reinterpret_cast<Fn>(g_img_base + g_hdr->orig_il2cpp_add_internal_call)(name, method);
}

__attribute__((visibility("default")))
void* ccr_il2cpp_resolve_icall(const char* name) {
  if (!g_streaming_dir.empty() && is_streaming_assets_icall(name)) {
    return reinterpret_cast<void*>(ccr_get_streaming_assets_path);
  }
  if (is_save_path_icall(name)) return reinterpret_cast<void*>(ccr_get_persistent_data_path);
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

// Unity calls static start-up methods before its own managers (time, scenes) exist, and engine calls crash until then.
// A method running on a scene component proves that it is up.
static bool engine_running(void* obj) {
  static bool running = false;
  if (running || !obj) return running;
  static auto subclass_of = reinterpret_cast<bool (*)(void*, void*, bool)>(rt_img_export("_il2cpp_class_is_subclass_of"));
  static void* component = find_il2cpp_class("UnityEngine", "MonoBehaviour");
  running = subclass_of && component && subclass_of(*static_cast<void**>(obj), component, false);
  if (running) rt_log("engine running");
  return running;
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
  if (g_have_main_tid && (!exc || *exc == nullptr) && pthread_equal(pthread_self(), g_unity_main_tid) && engine_running(obj)) {
    static uint64_t s_last_ms = 0;
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now_ms = static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
    if (now_ms - s_last_ms >= 100ULL) {
      s_last_ms = now_ms;
      rt_mp_ui_tick();
    }
    static uint64_t s_ach_ms = 0;
    if (now_ms - s_ach_ms >= 4ULL) {
      s_ach_ms = now_ms;
      intro_tick();
      rt_ach_tick();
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
