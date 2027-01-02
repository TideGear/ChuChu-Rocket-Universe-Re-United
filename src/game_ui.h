// Building blocks for adding to the game's own Unity UI from its sprites, fonts and text styles, all looked up in the running game.
#pragma once
#if defined(__ANDROID__) || defined(__APPLE__)
#define CCR_HOSTED 1                                       // the game's own code runs directly; android_rt/rt_android.h describes the host
#include "android_rt/rt_android.h"
#include <string.h>
#define SV
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
inline void* img_export(const char* name) { return rt_img_export(name); }
#else
#include "rt.h"
#endif
#include "game_addr.h"
#include "achievements.h"
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#pragma clang diagnostic ignored "-Wunused-function"     // each file uses some of these

namespace {
struct V2 { float x, y; }; struct V3 { float x, y, z; }; struct Col { float r, g, b, a; };
using Obj = u8*;

// ---------------------------------------------------------------- calling managed code
template <class F> F api(const char* n) { return reinterpret_cast<F>(img_export(n)); }
Obj type_of(const char* ns, const char* name) {
  static std::map<std::string, void*> cache; void*& c = cache[name];
  if (!c) c = find_il2cpp_class(ns, name);
  if (!c) { rt_log("achievements: class %s is missing", name); return nullptr; }
  static auto cls_type = api<SV void* (*)(void*)>("_il2cpp_class_get_type"); static auto type_obj = api<SV Obj (*)(void*)>("_il2cpp_type_get_object");
  return type_obj(cls_type(c));
}
// A Unity object whose native half is gone keeps its managed half; m_CachedPtr (+0x10) is null then.
bool alive(Obj o) { return o && *(void**)(o + 0x10); }
// Overloaded methods are named with their parameter types: "GetComponent(System.Type)".
void* method(void* cls, const char* name, u32 args) {
  static auto find = api<SV void* (*)(void*, const char*, int)>("_il2cpp_class_get_method_from_name"); const char* sig = strchr(name, '('); if (!sig) return find(cls, name, (int)args);
  static auto next = api<SV void* (*)(void*, void**)>("_il2cpp_class_get_methods"); static auto up = api<SV void* (*)(void*)>("_il2cpp_class_get_parent"); static auto mname = api<SV const char* (*)(void*)>("_il2cpp_method_get_name");
  static auto count = api<SV u32 (*)(void*)>("_il2cpp_method_get_param_count"); static auto param = api<SV void* (*)(void*, u32)>("_il2cpp_method_get_param"); static auto tname = api<SV char* (*)(void*)>("_il2cpp_type_get_name"); static auto release = api<SV void (*)(void*)>("_il2cpp_free");
  std::string want(name, sig);
  for (; cls; cls = up(cls)) for (void *it = nullptr, *m; (m = next(cls, &it));) {
    if (want != mname(m) || count(m) != args) continue;
    std::string have = "("; for (u32 i = 0; i < args; i++) { char* t = tname(param(m, i)); if (i) have += ','; have += t; release(t); }
    if (have + ')' == sig) return m;
  }
  return nullptr;
}
// Arguments follow il2cpp_runtime_invoke: a pointer to a value, or the object itself. A boxed or object result, or null.
Obj invoke(void* cls, Obj self, const char* name, std::initializer_list<const void*> args) {
  static std::map<std::pair<void*, std::string>, void*> cache;
  static auto run = api<SV Obj (*)(void*, void*, void**, void**)>("_il2cpp_runtime_invoke");
  auto [it, fresh] = cache.try_emplace({cls, std::string(name) + '/' + std::to_string(args.size())}, nullptr);
  if (fresh) { it->second = method(cls, name, (u32)args.size()); if (!it->second) rt_log("achievements: method %s/%d is missing", name, (int)args.size()); }
  if (!it->second) return nullptr;
  void* a[12] = {}; size_t n = 0; for (auto* p : args) a[n++] = const_cast<void*>(p);
  void* ex = nullptr; Obj r = run(it->second, self, a, &ex);
  if (ex) {
    static std::string last; char msg[512] = "";
    if (auto fmt = api<SV void (*)(void*, char*, int)>("_il2cpp_format_exception")) fmt(ex, msg, sizeof msg);
    std::string m = std::string(name) + ": " + msg; if (m != last) rt_log("achievements: %s", (last = m).c_str());
    return nullptr;
  }
  return r;
}
Obj call(Obj self, const char* name, std::initializer_list<const void*> args = {}) { return self ? invoke(*(void**)self, self, name, args) : nullptr; }
Obj scall(const char* ns, const char* cls, const char* name, std::initializer_list<const void*> args = {}) {
  static std::map<std::string, void*> cache; void*& c = cache[cls]; if (!c) c = find_il2cpp_class(ns, cls);
  return c ? invoke(c, nullptr, name, args) : nullptr;
}
template <class T> T unbox(Obj o, T def = {}) { return o ? *(T*)(o + 0x10) : def; }
Obj str(const std::string& s) { static auto f = api<SV Obj (*)(const char*)>("_il2cpp_string_new"); return f(s.c_str()); }
#ifdef CCR_HOSTED
std::string utf8(Obj s) { if (!s) return ""; std::string b((size_t)*(int*)(s + 0x10) * 3 + 1, 0); rt_il2cpp_string_to_utf8(s, b.data(), b.size()); b.resize(strlen(b.c_str())); return b; }
template <class F> F game(u32 a) { return reinterpret_cast<F>(g_img_base + a); }
#else
std::string utf8(Obj s) { return s ? rt_utf8(std::wstring((wchar_t*)(s + 0x14), *(int*)(s + 0x10)).c_str()) : ""; }
template <class F> F game(u32 a) { return reinterpret_cast<F>(g_img + g_hdr->machHeader + a); }
#endif
// The collector does not see this file's statics, so objects kept between frames are held through handles.
struct Held {
  u32 h = 0;
  void set(Obj o) {
    static auto mk = api<SV u32 (*)(void*, int)>("_il2cpp_gchandle_new"); static auto rm = api<SV void (*)(u32)>("_il2cpp_gchandle_free");
    if (h) rm(h); h = o ? mk(o, 0) : 0;
  }
  Obj get() const { static auto f = api<SV Obj (*)(u32)>("_il2cpp_gchandle_get_target"); Obj o = h ? f(h) : nullptr; return alive(o) ? o : nullptr; }
};

// ---------------------------------------------------------------- finding what the game has loaded
std::string name_of(Obj o) { Obj s = alive(o) ? call(o, "get_name") : nullptr; return utf8(s); }
template <class F> void each_loaded(const char* ns, const char* cls, F f) {
  Obj t = type_of(ns, cls); Obj a = t ? scall("UnityEngine", "Resources", "FindObjectsOfTypeAll", {t}) : nullptr;
  for (u64 i = 0, n = a ? *(u64*)(a + 0x18) : 0; i < n; i++) if (Obj o = ((Obj*)(a + 0x20))[i]; alive(o) && f(o)) return;
}
Obj loaded(const char* ns, const char* cls, const char* name) { Obj r = nullptr; each_loaded(ns, cls, [&](Obj o) { if (name_of(o) != name) return false; r = o; return true; }); return r; }
Obj sprite(const char* name) {
  static std::map<std::string, Held> cache; Held& h = cache[name]; if (Obj o = h.get()) return o;
  Obj r = nullptr; std::string file = std::string("/") + name + ".png";
  each_loaded("UnityEngine", "AssetBundle", [&](Obj b) {
    if (std::string n = name_of(b); n.find("sprites") == std::string::npos && n != "ui/gui_assets") return false;
    Obj names = call(b, "GetAllAssetNames");
    for (u64 i = 0, n = names ? *(u64*)(names + 0x18) : 0; i < n && !r; i++) {
      Obj s = ((Obj*)(names + 0x20))[i]; std::string p = utf8(s);
      if (p.size() > file.size() && p.ends_with(file)) r = call(b, "LoadAsset(System.String,System.Type)", {s, type_of("UnityEngine", "Sprite")});
    }
    return r != nullptr;
  });
  if (!r) r = loaded("UnityEngine", "Sprite", name);
  if (!r) rt_log("achievements: sprite %s is not loaded", name);
  h.set(r); return r;
}

// ---------------------------------------------------------------- building
struct Rt { V2 min, max, pos, size, pivot; };                 // the RectTransform fields, as the Unity editor shows them
constexpr V2 kMid{.5f, .5f};
void place(Obj t, const Rt& r) { call(t, "set_anchorMin", {&r.min}); call(t, "set_anchorMax", {&r.max}); call(t, "set_pivot", {&r.pivot}); call(t, "set_sizeDelta", {&r.size}); call(t, "set_anchoredPosition", {&r.pos}); }
Obj component(Obj o, const char* ns, const char* cls) { Obj t = type_of(ns, cls); Obj c = t ? call(o, "GetComponent(System.Type)", {t}) : nullptr; return alive(c) ? c : nullptr; }
Obj add(Obj go, const char* ns, const char* cls) { Obj t = type_of(ns, cls); return t ? call(go, "AddComponent", {t}) : nullptr; }
Obj go_of(Obj c) { return call(c, "get_gameObject"); }
Obj tr_of(Obj go) { return call(go, "get_transform"); }
void show(Obj go, bool on) { u8 b = on; call(go, "SetActive", {&b}); }
void destroy(Obj go) { if (alive(go)) scall("UnityEngine", "Object", "Destroy(UnityEngine.Object)", {go}); }
void parent(Obj t, Obj p) { u8 keep = 0; call(t, "SetParent", {p, &keep}); }
Obj node(Obj p, const char* name, const Rt& r) {              // -> RectTransform
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static void* cls = find_il2cpp_class("UnityEngine", "GameObject");
  Obj go = mk(cls); invoke(cls, go, ".ctor", {str(name)}); Obj t = add(go, "UnityEngine", "RectTransform"); if (p) parent(t, p); place(t, r); return t;
}
Obj image(Obj p, const char* spr, const Rt& r, Col c = {1, 1, 1, 1}, bool sliced = false) {
  Obj t = node(p, spr, r), im = add(go_of(t), "UnityEngine.UI", "Image"); int type = sliced; u8 off = 0;
  call(im, "set_sprite", {sprite(spr)}); call(im, "set_type", {&type}); call(im, "set_color", {&c}); call(im, "set_raycastTarget", {&off}); return t;
}
Obj clone(Obj go, Obj p) { u8 world = 0; Obj c = scall("UnityEngine", "Object", "Instantiate(UnityEngine.Object,UnityEngine.Transform,System.Boolean)", {go, p, &world}); return alive(c) ? tr_of(c) : nullptr; }
Obj find(Obj t, const char* path) { Obj r = alive(t) ? call(t, "Find", {str(path)}) : nullptr; if (!alive(r)) { rt_log("achievements: \"%s\" was not found", path); return nullptr; } return r; }

struct Style { Obj font, material; Col color; };
enum Align { Left = 513, Center = 514, Right = 516, TopLeft = 257 };        // TMPro.TextAlignmentOptions
void style(Obj text, const Style& s, float size, float least, Align al, bool wrap) {
  if (alive(s.font)) call(text, "set_font", {s.font}); if (alive(s.material)) call(text, "set_fontSharedMaterial", {s.material});
  u8 yes = 1, w = wrap, no = 0; int a = al, ellipsis = 1; call(text, "set_color", {&s.color}); call(text, "set_alignment", {&a}); call(text, "set_enableWordWrapping", {&w}); call(text, "set_overflowMode", {&ellipsis});
  call(text, "set_fontSize", {&size}); call(text, "set_fontSizeMax", {&size}); call(text, "set_fontSizeMin", {&least}); call(text, "set_enableAutoSizing", {&yes}); call(text, "set_raycastTarget", {&no});
}
// Text in the game's own component. A string id goes through the game's localisation, so it follows the chosen language.
Obj text(Obj p, Rt r, const Style& s, float size, float least, Align al, bool wrap, int32_t id, const std::string& fixed = "") {
  float room = size * 1.8f; r.size.y += room; r.pos.y += (r.pivot.y - .5f) * room;                                              // the fonts' lines are far taller than their letters: leave only the width to limit the size
  Obj t = node(p, "Text", r), go = go_of(t); show(go, false); Obj tx = add(go, "RTLTMPro", "RTLTextMeshPro"); style(tx, s, size, least, al, wrap);
  call(tx, "set_text", {str(fixed)});                          // before it wakes: RTLTextMeshPro.UpdateText fails on null
  if (id) { Obj l = add(go, "Hardlight.Localisation", "LocalisedUIString"); call(l, "FindTextTargets"); call(l, "set_Identifier", {&id}); call(l, "MakeDirty"); }
  show(go, true); return t;
}
Style style_of(Obj text) { Obj c = call(text, "get_color"); return {call(text, "get_font"), call(text, "get_fontSharedMaterial"), unbox<Col>(c, {1, 1, 1, 1})}; }

// ---------------------------------------------------------------- copies of the game's own buttons
void* class_of(Obj o) { return *(void**)o; }
Obj deep(Obj t, const char* name) {                           // a descendant by name, the first in hierarchy order
  for (int i = 0, n = unbox<int>(call(t, "get_childCount")); i < n; i++) { Obj c = call(t, "GetChild", {&i}); if (name_of(c) == name) return c; if (Obj r = deep(c, name)) return r; } return nullptr;
}
// The originals' scripts start the entry animations, hide things by platform and gate them by page state. Clones run without them.
void strip(Obj go, std::string_view also_keep = "") {
  static auto cname = api<SV const char* (*)(void*)>("_il2cpp_class_get_name"); u8 no = 0, yes = 1; Obj a = call(go, "GetComponentsInternal", {type_of("UnityEngine", "MonoBehaviour"), &no, &no, &yes, &no, nullptr});
  for (u64 i = 0, n = a ? *(u64*)(a + 0x18) : 0; i < n; i++) {
    Obj c = ((Obj*)(a + 0x20))[i]; if (!alive(c)) continue; std::string_view k = cname(class_of(c));
    if (k != "HLButton" && k != "Image" && k != "Touchable" && k != "AudioTrigger" && k != "RTLTextMeshPro" && k != "TextMeshProUGUI" && k != "TMP_SubMeshUI" && k != also_keep)
      scall("UnityEngine", "Object", "DestroyImmediate(UnityEngine.Object)", {c});
  }
}
void label(Obj text_tr, const std::string& s) {
  Obj go = go_of(text_tr), l = component(go, "Hardlight.Localisation", "LocalisedUIString"), t = component(go, "RTLTMPro", "RTLTextMeshPro"); u8 off = 0; if (l) call(l, "set_enabled", {&off}); if (t) call(t, "set_text", {str(s)});
}
// Give a cloned button its own click action. A delegate is made for a real instance method, then pointed at native code.
void on_click(Obj page, const char* any, Obj button, SV void (*fn)(Obj, void*)) {   // any: some method of the page without parameters
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static void* action = find_il2cpp_class("UnityEngine.Events", "UnityAction");
  void* m = method(class_of(page), any, 0); void* ev = class_of(call(button, "get_OnClick")); Obj e = mk(ev), a = mk(action); invoke(ev, e, ".ctor", {}); invoke(action, a, ".ctor", {page, &m}); *(void**)(a + 0x10) = (void*)fn;
  call(e, "AddListener", {a}); call(button, "set_OnClick", {e});
  u8 yes = 1; call(button, "set_Interactable", {&yes});
}
Obj button_in(Obj t) { return component(go_of(t), "Hardlight.UI", "HLButton"); }
void link(Obj a, int dir, Obj b) { if (!a || !b) return; ((Obj*)(a + 0x30))[dir] = b; }  // HLNavigation: up, down, left, right
enum { Up, Down, LeftOf, RightOf };
} // namespace

// A panel that rises at the bottom right. Heading, right and body may be a string id or fixed text. Main thread or any other.
struct UiText { int32_t id = 0; std::string text; };
void ui_banner(UiText heading, std::string corner, UiText title, UiText body, const char* icon);
