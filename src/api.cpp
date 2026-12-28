// il2cpp_* API exported to UnityPlayer.dll (Microsoft x64 ABI) -> recompiled code (System V ABI), and engine internal calls in the other direction.
#include "rt.h"
#include "icall.h"
#include <unordered_map>
#include <string_view>
typedef SV u64 (*F6)(u64, u64, u64, u64, u64, u64);
#define X extern "C" __declspec(dllexport)
#define REAL(n) static F6 f = (F6)img_export("_" #n)
#define API(n) X u64 n(u64 a, u64 b, u64 c, u64 d, u64 e, u64 g) { REAL(n); return f(a, b, c, d, e, g); }
#include "../gen/api.inc"
void* rt_override_icall(std::string_view name, void* thunk); void rt_extra_icalls(void (*add)(const char*, void*));  // game-specific replacements (plugins.cpp)
void* g_canvas_set_mode;                                      // engine function whose managed wrapper was stripped from the game (achievements_ui.cpp)
X void il2cpp_add_internal_call(const char* name, void* fn) {
  if (!strcmp(name, "UnityEngine.Canvas::set_renderMode")) g_canvas_set_mode = fn;
  REAL(il2cpp_add_internal_call); static bool once = (rt_extra_icalls([](const char* n, void* p) { f((u64)n, (u64)p, 0, 0, 0, 0); }), true); (void)once; static std::unordered_multimap<std::string_view, const ICall*> m;
  if (m.empty()) for (const ICall* i = g_icalls; i->name; i++) { std::string_view s = i->name; m.emplace(s, i); size_t p = s.find('('); if (p != s.npos) m.emplace(s.substr(0, p), i); }
  auto r = m.equal_range(name); if (r.first == r.second) return;   // never referenced by the game
  const ICall* best = r.first->second; *best->fn = fn; f((u64)name, (u64)rt_override_icall(name, best->thunk), 0, 0, 0, 0);
}
X void* il2cpp_resolve_icall(const char* n) { rt_log("engine asked for icall %s", n); return nullptr; }
X void il2cpp_set_find_plugin_callback(void*) {}
X void il2cpp_unity_install_unitytls_interface(const void* t) { REAL(il2cpp_unity_install_unitytls_interface); rt_log("engine TLS table %s", t ? "installed" : "is null"); f((u64)net_tls(t), 0, 0, 0, 0, 0); }
X void il2cpp_set_memory_callbacks(void*) {}
static void (*g_logcb)(const char*); static SV void logthunk(const char* s) { if (g_logcb) g_logcb(s); }
X void il2cpp_register_log_callback(void (*cb)(const char*)) { REAL(il2cpp_register_log_callback); g_logcb = cb; f((u64)logthunk, 0, 0, 0, 0, 0); }
static void (*g_reg)(void**, int, void*); static void (*g_ws)(); static void (*g_we)(); static SV void rthunk(void** a, int n, void* u) { g_reg(a, n, u); } static SV void ws() { if (g_ws) g_ws(); } static SV void we() { if (g_we) g_we(); }
X void* il2cpp_unity_liveness_calculation_begin(void* filter, int max, void (*cb)(void**, int, void*), void* user, void (*s)(), void (*e)()) { REAL(il2cpp_unity_liveness_calculation_begin); g_reg = cb; g_ws = s; g_we = e; return (void*)f((u64)filter, max, (u64)rthunk, (u64)user, (u64)ws, (u64)we); }
static thread_local void (*t_walk)(const void*, void*); static SV void wthunk(const void* i, void* u) { t_walk(i, u); }
X void il2cpp_current_thread_walk_frame_stack(void (*cb)(const void*, void*), void* u) { REAL(il2cpp_current_thread_walk_frame_stack); t_walk = cb; f((u64)wthunk, (u64)u, 0, 0, 0, 0); }
X void il2cpp_thread_walk_frame_stack(void* t, void (*cb)(const void*, void*), void* u) { REAL(il2cpp_thread_walk_frame_stack); t_walk = cb; f((u64)t, (u64)wthunk, (u64)u, 0, 0, 0); }
X u64 il2cpp_init(const char* d) { REAL(il2cpp_init); rt_prestack(); rt_log("il2cpp_init"); u64 r = f((u64)d, 0, 0, 0, 0, 0); rt_log("il2cpp_init done"); return r; }
X u64 il2cpp_init_utf16(const wchar_t* d) { return il2cpp_init(rt_utf8(d).c_str()); }
X u64 il2cpp_thread_attach(void* d) { REAL(il2cpp_thread_attach); rt_prestack(); return f((u64)d, 0, 0, 0, 0, 0); }
X u32 il2cpp_gchandle_new(void* o, bool p) { REAL(il2cpp_gchandle_new); return (u32)f((u64)o, p, 0, 0, 0, 0); }
X u32 il2cpp_gchandle_new_weakref(void* o, bool p) { REAL(il2cpp_gchandle_new_weakref); return (u32)f((u64)o, p, 0, 0, 0, 0); }
X bool il2cpp_class_is_subclass_of(void* a, void* b, bool c) { REAL(il2cpp_class_is_subclass_of); return (u8)f((u64)a, (u64)b, c, 0, 0, 0) != 0; }
