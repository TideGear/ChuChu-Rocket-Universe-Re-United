// The Achievements page and the unlock banner, built inside the game's own Unity UI from its own sprites, fonts and
// text styles. No game asset is copied: everything is looked up in the running game. Only the medals are drawn (medal.h).
//
// Shared by Windows and Mac (game version Mac 1.2.1) and by Android, iPhone and iPad (iOS 1.3.0). All but Windows build it
// through android_rt/rt_ach_ui.cpp.
//
// On 1.3.0 the cut levels have a page of the same kind (cut_levels_ui.h).
//
// The page uses the Settings dialog's "Support tvOS" screen, which neither version shows. The dialog
// therefore supplies the panel, the title bar, the transition and the Back button.
#include "game_ui.h"
#include "medal.h"
#include <math.h>
#include <time.h>
#include <algorithm>
#include <chrono>
#include <deque>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
void mp_ui_tick();                                            // multiplayer_ui.cpp (others: rt_ach_ui.cpp)
extern void* g_canvas_set_mode;                               // api.cpp (others: rt_ach_ui.cpp); null on iPhone and iPad

namespace {
#ifdef __aarch64__
constexpr int kSmallestMip = 1;
#else
constexpr int kSmallestMip = 4;                               // DXT5 blocks
#endif
constexpr int kSupport = 9;                                   // SettingsPage.State.Support
constexpr int32_t kAchievements = -413680688;                 // Strings.BUTTONS_SETTINGS_ACHIEVEMENTS
// ---------------------------------------------------------------- the medals
Obj medal_sprite(Medal kind) {
  static Held made[3]; Held& h = made[(int)kind]; if (Obj o = h.get()) return o;
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static auto arr = api<SV Obj (*)(void*, u64)>("_il2cpp_array_new"); static void *tex = find_il2cpp_class("UnityEngine", "Texture2D"), *col = find_il2cpp_class("UnityEngine", "Color");
  int n = 512, rgba32 = 4, clamp = 1, keep = 32; u8 yes = 1; float unit = 100; float rect[4] = {0, 0, (float)n, (float)n}; V2 mid = kMid;   // keep: HideFlags.DontUnloadUnusedAsset
  Obj t = mk(tex); invoke(tex, t, ".ctor", {&n, &n, &rgba32, &yes}); if (!alive(t)) return nullptr;
  auto px = draw_medal(kind, n); Obj colors = arr(col, px.size()); for (int y = 0; y < n; y++) memcpy(colors + 0x20 + (size_t)y * n * sizeof(MedalPixel), &px[(size_t)(n - 1 - y) * n], n * sizeof(MedalPixel));   // Unity's rows start at the bottom
  call(t, "SetPixels", {colors}); call(t, "Apply", {&yes, &yes}); call(t, "set_wrapMode", {&clamp}); call(t, "set_hideFlags", {&keep});
  Obj s = scall("UnityEngine", "Sprite", "Create", {t, rect, &mid, &unit}); if (!alive(s)) return nullptr; call(s, "set_hideFlags", {&keep}); h.set(s); return s;
}
// A constellation drawing with smaller versions for smooth scaling. The atlas the sprites use has none, and both copies are
// marked as linear for the star map's own shader, so they would come out too bright here. The graphics card copies the compressed
// blocks from the map's texture into one marked as sRGB.
Obj symbol_sprite(const char* name) {
  static std::map<std::string, Held> made; Held& h = made[name]; if (Obj o = h.get()) return o;
  Obj from = nullptr; std::string file = std::string("/") + std::string(name).substr(0, strlen(name) - 5) + ".mat";           // constellation_x_back is the main texture of constellation_x.mat
  each_loaded("UnityEngine", "AssetBundle", [&](Obj b) {
    if (name_of(b) != "ui/common") return false; Obj names = call(b, "GetAllAssetNames");
    for (u64 i = 0, n = names ? *(u64*)(names + 0x18) : 0; i < n && !from; i++) {
      Obj e = ((Obj*)(names + 0x20))[i]; if (!utf8(e).ends_with(file)) continue;
      Obj m = call(b, "LoadAsset(System.String,System.Type)", {e, type_of("UnityEngine", "Material")}); if (alive(m)) from = call(m, "get_mainTexture");
    }
    return true;
  });
  int size = alive(from) ? unbox<int>(call(from, "get_width")) : 0, format = alive(from) ? unbox<int>(call(from, "get_format")) : 0, clamp = 1, keep = 32, zero = 0; u8 yes = 1, no = 0; if (!size || size & (size - 1)) { rt_log("achievements: %s has no texture", name); return sprite(name); }
#ifdef CCR_HOSTED
  static auto support = reinterpret_cast<int (*)()>(api<void* (*)(const char*)>("_il2cpp_resolve_icall")("UnityEngine.SystemInfo::GetCopyTextureSupport"));
  if (!support || !(support() & 1)) return sprite(name);       // CopyTextureSupport.Basic: some OpenGL ES 3.0 and 3.1 devices lack it
#endif
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static void* tex = find_il2cpp_class("UnityEngine", "Texture2D"); Obj t = mk(tex); invoke(tex, t, ".ctor", {&size, &size, &format, &yes}); if (!alive(t)) return sprite(name);
  call(t, "Apply", {&no, &yes}); call(t, "set_wrapMode", {&clamp}); call(t, "set_hideFlags", {&keep});
  for (int m = 0, w = size; w >= kSmallestMip; m++, w /= 2) scall("UnityEngine", "Graphics", "CopyTexture", {from, &zero, &m, &zero, &zero, &w, &w, t, &zero, &m, &zero, &zero});
  float unit = 100, rect[4] = {0, 0, (float)size, (float)size}; V2 mid = kMid; Obj s = scall("UnityEngine", "Sprite", "Create", {t, rect, &mid, &unit}); if (!alive(s)) return sprite(name);
  call(s, "set_hideFlags", {&keep}); h.set(s); return s;
}
Obj medal(Obj p, const AchRow& a, V2 at, float size) {         // at: from the middle of the left edge
  auto picture = [](Obj t, Obj s) { Obj im = add(go_of(t), "UnityEngine.UI", "Image"); u8 off = 0; call(im, "set_sprite", {s}); call(im, "set_raycastTarget", {&off}); };
  Obj s = medal_sprite(a.lift_off ? Medal::LiftOff : a.gold ? Medal::Gold : Medal::Silver); if (!s) return image(p, "icon_award_star", {{0, .5f}, {0, .5f}, at, {size, size}, kMid});
  Obj t = node(p, "Medal", {{0, .5f}, {0, .5f}, at, {size, size}, kMid}); picture(t, s);
  float x = a.lift_off ? .44f : .497f, y = a.lift_off ? .608f : .564f, half = a.lift_off ? .2025f : .225f; Obj sym = node(t, a.symbol, {{x - half, y - half}, {x + half, y + half}, {0, 0}, {0, 0}, kMid}); picture(sym, symbol_sprite(a.symbol));
  if (a.lift_off) { V3 turn{0, 0, 39}; call(sym, "set_localEulerAngles", {&turn}); } return t;
}

// ---------------------------------------------------------------- the page
struct Page { Held screen, root, area, content, thumb; float scroll = 0, target = 0, max = 0, view = 1, full = 0, drag = 0; bool dragging = false; } g_page;
const char* const kButtons = "[Container] Settings/[Container] [AB] Main Buttons/";

std::string date(int64_t at) { time_t t = (time_t)at; struct tm lt{}; char b[32] = "";
#ifdef CCR_HOSTED
  bool ok = localtime_r(&t, &lt);
#else
  bool ok = !localtime_s(&lt, &t);
#endif
  if (at > 0 && ok) strftime(b, sizeof b, "%Y-%m-%d", &lt); return b; }

void set_title(Obj title, int32_t id, const char* fixed) {
  for (int i = 0, n = unbox<int>(call(title, "get_childCount")); i < n; i++) {
    Obj c = call(title, "GetChild", {&i}); if (!name_of(c).starts_with("[Text")) continue; u8 on = id != 0;
    Obj l = component(go_of(c), "Hardlight.Localisation", "LocalisedUIString"); if (l) { call(l, "set_enabled", {&on}); if (on) { call(l, "set_Identifier", {&id}); call(l, "MakeDirty"); } }
    Obj t = component(go_of(c), "RTLTMPro", "RTLTextMeshPro"); if (t && !on) call(t, "set_text", {str(fixed)});
  }
}
void build(Obj screen, Obj content_root) {
  auto button = [&](const char* rest) { return find(content_root, (std::string(kButtons) + rest).c_str()); };
  Obj card_base = button("[Container] Settings Toggles/[Container] [scriptAnim 0.20] Music Toggle/[Image] Base");
  Obj card_text = button("[Container] Settings Toggles/[Container] [scriptAnim 0.20] Music Toggle/[Text - RTLTMP] Music");
  Obj body_text = find(screen, "[Text - RTLTMP] [scriptAnim 0.2] Support Text"), link = find(screen, "[Text - RTLTMP] [scriptAnim 0.23] Support Link");
  Obj title = find(screen, "[Container] [scriptAnim 0.15] Title");
  if (!card_base || !card_text || !body_text || !title) { rt_log("achievements: the Settings page lacks part %d", !card_base ? 1 : !card_text ? 2 : !body_text ? 3 : 4); return; }
  show(go_of(body_text), false); if (link) show(go_of(link), false);
  set_title(title, kAchievements, "");
  Style head = style_of(component(go_of(card_text), "RTLTMPro", "RTLTextMeshPro")), body = style_of(component(go_of(body_text), "RTLTMPro", "RTLTextMeshPro"));

  auto rows = ach_rows(); int total = (int)rows.size(), got = 0; for (auto& r : rows) got += r.unlocked;
  Obj root = node(screen, "Achievements", {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid});

  // How many are done: a star, the count and a bar made from the game's rounded panel.
  image(root, "icon_award_star", {{0, 1}, {0, 1}, {150, -128}, {140, 140}, kMid});
  text(root, {{0, 1}, {0, 1}, {222, -130}, {250, 90}, {0, .5f}}, body, 60, 30, Left, false, 0, std::to_string(got) + " / " + std::to_string(total));
  Obj bar = image(root, "panel_round_20px", {{0, 1}, {1, 1}, {182, -130}, {-600, 40}, kMid}, {.80f, .52f, .30f, .55f}, true);
  if (got) image(bar, "panel_round_20px", {{0, 0}, {std::max(.022f, (float)got / total), 1}, {0, 0}, {-12, -12}, kMid}, {1, .80f, .16f, 1}, true);

  constexpr float top = 196, bottom = 44, side = 92, bar_w = 22, gap = 22, card_h = 178;
  Obj view = node(root, "View", {{0, 0}, {1, 1}, {0, (bottom - top) / 2}, {-2 * side, -(top + bottom)}, kMid}); add(go_of(view), "UnityEngine.UI", "Image");
  u8 hidden = 0; call(add(go_of(view), "UnityEngine.UI", "Mask"), "set_showMaskGraphic", {&hidden});                            // a stencil: RectMask2D cannot follow the panel's tilt
  int lines = (total + 1) / 2; float full = lines * (card_h + gap) + gap;
  Obj content = node(view, "Content", {{0, 1}, {1, 1}, {-(bar_w + gap) / 2, 0}, {-(bar_w + gap), full}, {.5f, 1}});
  for (int i = 0; i < total; i++) {
    const AchRow& r = rows[i]; float x = (float)(i % 2) / 2, y = -(gap + (i / 2) * (card_h + gap));
    Obj card = node(content, "Card", {{x, 1}, {x + .5f, 1}, {0, y}, {-gap, card_h}, {.5f, 1}});
    Obj back = node(card, "Back", {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid});
    if (!r.unlocked) { Obj g = add(go_of(back), "UnityEngine", "CanvasGroup"); float a = .5f; call(g, "set_alpha", {&a}); }
    clone(go_of(card_base), back);
    medal(back, r, {92, -4}, 168);
    std::string when = r.unlocked ? date(r.unlocked_at) : "";
    text(card, {{0, 1}, {1, 1}, {92, -20}, {-226, 74}, {.5f, 1}}, r.unlocked ? head : body, 52, 26, Left, false, r.title);
    text(card, {{0, 0}, {1, 0}, {when.empty() ? 92.f : -12.f, 20}, {when.empty() ? -226.f : -434.f, 62}, {.5f, 0}}, body, 38, 22, Left, false, r.desc);
    if (!when.empty()) text(card, {{1, 0}, {1, 0}, {-28, 20}, {190, 62}, {1, 0}}, body, 34, 20, Right, false, 0, when);
  }
  Obj track = image(view, "panel_round_8px", {{1, 0}, {1, 1}, {0, 0}, {bar_w, -2 * gap}, {1, .5f}}, {.80f, .52f, .30f, .45f}, true);
  Obj thumb = image(track, "panel_round_8px", {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid}, {1, .55f, .10f, 1}, true);
  g_page.full = full; g_page.area.set(view); g_page.scroll = g_page.target = 0; g_page.dragging = false;
  g_page.root.set(root); g_page.content.set(content); g_page.thumb.set(thumb);
}
bool page_visible() { Obj r = g_page.root.get(); return r && unbox<u8>(call(go_of(r), "get_activeInHierarchy")); }

void page_tick(unsigned pad, float pad_y, float dt) {
  if (!page_visible()) return; struct Rect { float x, y, w, h; }; g_page.view = std::max(1.f, unbox<Rect>(call(g_page.area.get(), "get_rect")).h); g_page.max = std::max(0.f, g_page.full - g_page.view);   // the height follows the window's shape
  auto key = [](int k) { return unbox<u8>(scall("UnityEngine", "Input", "GetKey(UnityEngine.KeyCode)", {&k})) != 0; };
  float v = pad_y; if (key(273) || key(119) || pad & 1) v += 1; if (key(274) || key(115) || pad & 2) v -= 1;                    // up, W, D-pad up; down, S, D-pad down
  if (key(280)) v += 2.5f; if (key(281)) v -= 2.5f; g_page.target -= std::clamp(v, -2.5f, 2.5f) * 1300 * dt;                     // Page Up, Page Down
  if (key(278)) g_page.target = 0; if (key(279)) g_page.target = g_page.max;
  g_page.target -= unbox<V2>(scall("UnityEngine", "Input", "get_mouseScrollDelta")).y * 120;
  int left = 0; bool down = unbox<u8>(scall("UnityEngine", "Input", "GetMouseButton", {&left})); float y = unbox<V3>(scall("UnityEngine", "Input", "get_mousePosition")).y;
  if (down && g_page.dragging) g_page.target += (y - g_page.drag) * 2436.f / std::max(1, unbox<int>(scall("UnityEngine", "Screen", "get_width"), 1280));
  g_page.dragging = down; g_page.drag = y;
  g_page.target = std::clamp(g_page.target, 0.f, g_page.max); g_page.scroll += (g_page.target - g_page.scroll) * std::min(1.f, dt * 18);
  float all = g_page.view + g_page.max; V2 pos{-22, g_page.scroll}, lo{0, 1 - (g_page.scroll + g_page.view) / all}, hi{1, 1 - g_page.scroll / all};
  if (Obj c = g_page.content.get()) call(c, "set_anchoredPosition", {&pos}); if (Obj t = g_page.thumb.get()) { call(t, "set_anchorMin", {&lo}); call(t, "set_anchorMax", {&hi}); }
}

#ifdef CCR_GAME_130
} // namespace
#include "cut_levels_ui.h"
namespace {
#endif

// ---------------------------------------------------------------- the banner
struct Banner { UiText heading; std::string corner; UiText title, body; std::string icon; bool unlock; AchRow row; }; std::mutex g_mu; std::deque<Banner> g_queue;
Held g_banner, g_panel; float g_time;

// iPhone builds of Unity cannot make a canvas that covers the screen. There the banner goes on one of the game's own.
Obj screen_canvas() {
  Obj best = nullptr; int rank = 0;
  each_loaded("UnityEngine", "Canvas", [&](Obj c) {
    int mode = unbox<int>(call(c, "get_renderMode"), 2); if (mode == 2 || !unbox<u8>(call(c, "get_isRootCanvas")) || !unbox<u8>(call(c, "get_enabled")) || !unbox<u8>(call(go_of(c), "get_activeInHierarchy"))) return false;
    int r = (mode == 0 ? 200000 : 100000) + unbox<int>(call(c, "get_sortingOrder")); if (r > rank) rank = r, best = c;    // an overlay canvas first
    return false;
  });
  return best;
}
void set_layer(Obj t, int layer) { call(go_of(t), "set_layer", {&layer}); for (int i = 0, n = unbox<int>(call(t, "get_childCount")); i < n; i++) set_layer(call(t, "GetChild", {&i}), layer); }

bool banner_build(const Banner& b) {
  Style s{loaded("TMPro", "TMP_FontAsset", "TT Supermolot Black SDF"), loaded("UnityEngine", "Material", "TT Supermolot Black SDF Title (Outline, Shadow)"), {1, 1, 1, 1}};
  if (!s.font) return false;                                  // still loading: try again on a later frame
  Obj host = g_canvas_set_mode ? nullptr : screen_canvas(); if (!g_canvas_set_mode && !host) return false;
  Obj root = node(host ? tr_of(go_of(host)) : nullptr, "Banner", host ? Rt{{1, 0}, {1, 0}, {0, 0}, {0, 0}, {1, 0}} : Rt{{0, 0}, {0, 0}, {0, 0}, {0, 0}, kMid}), go = go_of(root);
  if (!host) scall("UnityEngine", "Object", "DontDestroyOnLoad", {go});
  Obj canvas = add(go, "UnityEngine", "Canvas"); int order = 30000; u8 above_all = 1; if (host) call(canvas, "set_overrideSorting", {&above_all}); call(canvas, "set_sortingOrder", {&order});
  int channels = 25; call(canvas, "set_additionalShaderChannels", {&channels});                                                  // TexCoord1, Normal and Tangent, which TextMesh Pro's shader reads
  if (g_canvas_set_mode) reinterpret_cast<void (*)(Obj, int)>(g_canvas_set_mode)(canvas, 0);                                   // ScreenSpaceOverlay; a new canvas is in world space
  int mode = unbox<int>(call(canvas, "get_renderMode"), -1); if (mode && !host) rt_log("banner canvas has render mode %d", mode);
  if (host) {
    struct Rect { float x, y, w, h; }; Rect size = unbox<Rect>(call(tr_of(go_of(host)), "get_rect")); float k = size.w > 0 && size.h > 0 ? sqrtf(size.w / 2436 * (size.h / 1370)) : 1;   // what the scaler below works out
    V3 scale{k, k, 1}; call(root, "set_localScale", {&scale});
  } else {
    Obj scaler = add(go, "UnityEngine.UI", "CanvasScaler"); int with_screen = 1; V2 ref{2436, 1370}; float half = .5f;
    call(scaler, "set_uiScaleMode", {&with_screen}); call(scaler, "set_referenceResolution", {&ref}); call(scaler, "set_matchWidthOrHeight", {&half});
  }
  Obj panel = node(root, "Panel", {{1, 0}, {1, 0}, {24, -300}, {900, 214}, {1, 0}});                             // runs off the right edge, like the game's own headers
  // The game's title tab, standing on the bottom of the screen with its round corner on top. The extra height hides the flat edge
  // below the screen, also while the panel overshoots.
  constexpr float below = 90; for (auto [name, grow, x] : {std::tuple{"panel_header_highlight", V2{48, 60}, -8.f}, {"panel_header_base", V2{0, 0}, 0.f}})
    image(panel, name, {{0, 0}, {1, 1}, {x, -below / 2}, {grow.x, grow.y + below}, kMid}, {1, 1, 1, 1}, true);
  if (b.unlock) medal(panel, b.row, {112, -6}, 200); else image(panel, b.icon.c_str(), {{0, .5f}, {0, .5f}, {112, 4}, {150, 150}, kMid});
  Style pale = {s.font, s.material, {1, .93f, .55f, 1}};
  text(panel, {{0, 1}, {1, 1}, {84, -20}, {-264, 46}, {.5f, 1}}, pale, 34, 18, Left, false, b.heading.id, b.heading.text);
  if (!b.corner.empty()) text(panel, {{1, 1}, {1, 1}, {-64, -20}, {200, 46}, {1, 1}}, pale, 34, 18, Right, false, 0, b.corner);
  text(panel, {{0, .5f}, {1, .5f}, {84, 2}, {-264, 72}, kMid}, s, 56, 26, Left, false, b.title.id, b.title.text);
  text(panel, {{0, 0}, {1, 0}, {84, 20}, {-264, 50}, {.5f, 0}}, s, 36, 18, Left, false, b.body.id, b.body.text);
  if (host) set_layer(root, unbox<int>(call(go_of(host), "get_layer")));
  g_banner.set(go); g_panel.set(panel); g_time = 0; return true;
}
void banner_tick(float dt) {
  static float wait;                                          // collect unlocks that arrive together
  if (Obj panel = g_panel.get()) {
    constexpr float in = .35f, stay = 5, out = .3f; float k; { std::lock_guard<std::mutex> l(g_mu); if (!g_queue.empty() && !g_queue.front().unlock && g_time < in + stay) g_time = std::max(g_time, in + stay - .1f); }   // a newer message replaces this one
    g_time += std::min(dt, .05f);
    if (g_time < in) { float t = g_time / in - 1; k = 1 + t * t * (2.7f * t + 1.7f); }                                           // slides in with a small overshoot, like the game's own pop-ups
    else k = 1 - std::clamp((g_time - in - stay) / out, 0.f, 1.f);
    V2 pos{24, 300 * k - 300}; call(panel, "set_anchoredPosition", {&pos});
    if (g_time > in + stay + out) { destroy(g_banner.get()); g_banner.set(nullptr); g_panel.set(nullptr); wait = 0; }
    return;
  }
  Banner b; int n = 1; {
    std::lock_guard<std::mutex> l(g_mu); if (g_queue.empty()) return; b = g_queue.front(); if (b.unlock) while (n < (int)g_queue.size() && g_queue[n].unlock) n++; }
  if (b.unlock) {
    if ((wait += dt) < .3f) return; auto rows = ach_rows(); int got = 0; for (auto& r : rows) got += r.unlocked; std::string progress = std::to_string(got) + " / " + std::to_string(rows.size());
    if (n > 1) b.title = {0, progress}, b.body = {}; else b.corner = progress;                                                 // several at once, from progress already in the save
  }
  if (!banner_build(b)) return;
  std::lock_guard<std::mutex> l(g_mu); g_queue.erase(g_queue.begin(), g_queue.begin() + n);
}
#ifdef CCR_GAME_130
bool our_page() { return g_page.root.get() || g_list.root.get(); }
bool our_page_visible() { return page_visible() || cut_visible(); }
#else
bool our_page() { return g_page.root.get() != nullptr; }
bool our_page_visible() { return page_visible(); }
#endif
using SetState = SV void (*)(void*, int, int, void*, void*, void*);
} // namespace

void ach_ui_unlocked(const AchRow& row) { std::lock_guard<std::mutex> l(g_mu); g_queue.push_back({{kAchievements, ""}, "", {row.title, ""}, {row.desc, ""}, "", true, row}); }
void ui_banner(UiText heading, std::string corner, UiText title, UiText body, const char* icon) { std::lock_guard<std::mutex> l(g_mu); g_queue.push_back({heading, corner, title, body, icon, false, {}}); }

// Both pages use the spare screen, one at a time.
namespace {
void open_page(bool cut) {
  const char* what = cut ? "cut levels" : "achievements";
  Obj page = nullptr; each_loaded("Hardlight.UI", "SettingsPage", [&](Obj p) { if (!*(Obj*)(p + at::kMachine) || !unbox<u8>(call(go_of(p), "get_activeInHierarchy"))) return false; page = p; return true; });
  if (!page) { rt_log("%s: the Settings page is not open", what); return; }
  Obj root = tr_of(go_of(page)); if (!name_of(root).starts_with("[AB] Content Root")) root = find(root, "[AB] Content Root");
  Obj screen = root ? find(root, "[Container] Support tvOS") : nullptr; if (!screen) { rt_log("%s: the Settings page has no %s", what, root ? "spare screen" : "content"); return; }
  g_page.screen.set(screen); if (Obj old = g_page.root.get()) destroy(go_of(old)); g_page.root.set(nullptr);
#ifdef CCR_GAME_130
  if (Obj old = g_list.root.get()) destroy(go_of(old)); g_list.root.set(nullptr);
  if (cut) {
    if (Obj title = find(screen, "[Container] [scriptAnim 0.15] Title")) set_title(title, 0, "Cut Levels");
    for (const char* name : {"[Text - RTLTMP] [scriptAnim 0.2] Support Text", "[Text - RTLTMP] [scriptAnim 0.23] Support Link"}) if (Obj t = find(screen, name)) show(go_of(t), false);
    cut_build(screen, root);
  } else
#endif
  build(screen, root);
  if (!our_page()) { rt_log("%s: the page was not built", what); return; }
  void* method = *game<void**>(at::SetStateMethod);                    // MethodInfo of StateMachine<SettingsPage.State>.SetState, filled in when the page opened
  game<SetState>(at::SetState)(*(void**)(page + at::kMachine), kSupport, 1, nullptr, nullptr, method);
  rt_log("%s page opened", what);
}
} // namespace
void ach_ui_open() {
#ifdef CCR_GAME_130
  g_title.direct = false;
#endif
  open_page(false);
}
#ifdef CCR_GAME_130
// Replaces the call of MetagameManager.StoreGameResult when a level ends. Cut levels have no place in the story, whose save would
// otherwise hold a result that the game cannot assign at the next start.
extern "C"
#ifdef _WIN32
__declspec(dllexport)
#endif
SV void ccr_store_result(uint8_t* manager, uint8_t* result, void* method) {
  if (result && !*reinterpret_cast<int*>(result + 0x14)) { rt_log("cut levels: finished with %d stars", *reinterpret_cast<int*>(result + 0x10)); return; }   // MetaNodeID, Stars
  game<SV void (*)(Obj, Obj, void*)>(at::StoreGameResult)(manager, result, method);
}
#endif

// SettingsPage.Action_OnBack sends the Support screen back to Legal. Ours was opened from the first screen.
extern "C"
#ifndef CCR_HOSTED
__declspec(dllexport)
#endif
SV void ccr_settings_back(void* machine, int state, int force, void* a, void* b, void* method) {
#ifdef CCR_GAME_130
  if (cut_visible() && g_title.direct) g_title.closing = true, g_title.direct = false;                                          // opened from the title screen: back to it
#endif
  game<SetState>(at::SetState)(machine, our_page_visible() ? 0 : state, force, a, b, method);
}

#ifdef CCR_GAME_130
// Each of the game's achievements watches the progress object of one constellation or level. Loading a save replaces those
// objects, and in version 1.3.0 that happens after AchievementManager has started, so nothing unlocks until the next launch.
// When they no longer match, this makes AchievementManager start over, with the steps of its own shutdown and startup.
static void refresh_achievements() {
  constexpr int kNoAchievement = static_cast<int>(0xb6fa1284);
  auto ready = [](u32 at) { void* p = *game<void**>(at); return reinterpret_cast<uintptr_t>(p) & 1 ? nullptr : static_cast<Obj>(p); };   // odd: not loaded yet
  auto ref = [](Obj o, int at) { return *reinterpret_cast<Obj*>(o + at); };
  auto num = [](Obj o, int at) { return *reinterpret_cast<int*>(o + at); };
  auto item = [&](Obj list, int i) { return ref(ref(list, 0x10), 0x20 + 8 * i); };
  Obj cls = ready(at::MetagameStateClass), statics = cls ? ref(cls, 0xb8) : nullptr, get_method = ready(at::GetMetagameManagerMethod), clear_method = ready(at::AchievementListClearMethod);
  if (!statics || !get_method || !clear_method) return;

  // AchievementManager listens to MetagameState.OnFeedbackNodeStateViaUpdate, which is how to find it.
  static void* wanted = find_il2cpp_class("", "AchievementManager");
  Obj event = ref(statics, 0x48), manager = nullptr;
  if (!event || !wanted) return;
  auto match = [&](Obj d) { Obj t = d ? ref(d, 0x20) : nullptr; if (t && *reinterpret_cast<void**>(t) == wanted) manager = t; };
  if (Obj all = ref(event, 0x68)) for (int i = 0, n = num(all, 0x18); i < n; i++) match(ref(all, 0x20 + 8 * i));
  else match(event);
  Obj list = manager ? ref(manager, 0x10) : nullptr, system = manager ? ref(manager, 0x30) : nullptr;
  if (!list || !system || !num(list, 0x18)) return;
  Obj metagame = game<SV Obj (*)(Obj, void*)>(at::GetMetagameManager)(system, get_method);
  if (!metagame || !ref(metagame, 0x10) || !ref(metagame, 0x18)) return;

  // The first achievement belongs to the first constellation that has one.
  Obj graphs = game<SV Obj (*)(Obj, void*)>(at::GraphsInZoneOrder)(ref(metagame, 0x10), nullptr), current = nullptr;
  for (int i = 0, n = graphs ? num(graphs, 0x18) : 0; i < n && !current; i++)
    if (Obj g = item(graphs, i); num(g, 0x50) != kNoAchievement) current = game<SV Obj (*)(Obj, int, void*)>(at::GetGraphState)(ref(metagame, 0x18), num(g, 0x18), nullptr);
  if (!current || ref(item(list, 0), 0x38) == current) return;

  for (int i = 0; i < num(list, 0x18); i++) {
    Obj a = item(list, i), k = ref(a, 0);
    reinterpret_cast<SV void (*)(Obj, void*)>(ref(k, 0x1b8))(a, ref(k, 0x1c0));       // OnDestroy: stop listening
  }
  game<SV void (*)(Obj, void*)>(at::ListClear)(list, clear_method);
  game<SV void (*)(Obj, void*)>(at::AddAchievements)(manager, nullptr);
  game<SV void (*)(Obj, void*)>(at::AchievementsOnLogin)(manager, nullptr);                          // reports what is already complete
  rt_log("achievements: watching the loaded save");
}

// Replaces GameCenterAccessPointWrapper.Awake, on the title and pause screens. There is no Game Center here, and Settings has the
// achievements, so the button and the outline behind it are switched off. Without its Awake the wrapper counts Game Center as
// unavailable and does nothing more.
#ifdef _WIN32
extern "C" __declspec(dllexport)
#else
extern "C"
#endif
SV void ccr_hide_game_center(uint8_t* wrapper, void*) {
  for (int at : {0x20, 0x30})                                                      // m_buttonCanvasGroup, m_highlightCanvasGroup
    if (Obj group = *reinterpret_cast<Obj*>(wrapper + at); alive(group)) show(go_of(group), false);
}
#endif

#if defined(CCR_GAME_130) && !defined(CCR_HOSTED)
// The 1.3.0 puzzle HUD binds the controller shoulder button but misses the PC Play keys.
static void puzzle_keyboard() {
  auto pressed = [](int key) { return unbox<u8>(scall("UnityEngine", "Input", "GetKeyDown(UnityEngine.KeyCode)", {&key})); };
  if (!pressed(32) && !pressed(13)) return;
  if (unbox<float>(scall("UnityEngine", "Time", "get_timeScale")) <= 0) return;
  each_loaded("Game.UI", "OverlayHudGameModePuzzle", [](Obj hud) {
    if (!unbox<u8>(call(hud, "get_isActiveAndEnabled"))) return false;
    Obj play = deep(tr_of(go_of(hud)), "[Button] Play Puzzle");
    Obj b = play ? button_in(play) : nullptr;
    if (!b || !unbox<u8>(call(b, "get_isActiveAndEnabled")) || !unbox<u8>(call(b, "IsInteractable"))) return false;
    call(b, "Press");
    return true;
  });
}
#endif

void ach_ui_tick(unsigned pad_buttons, float pad_y) {
  using Clock = std::chrono::steady_clock; static auto last = Clock::now(); auto now = Clock::now();
  float dt = std::min(.1f, std::chrono::duration<float>(now - last).count()); last = now;
  page_tick(pad_buttons, pad_y, dt); mp_ui_tick(); banner_tick(dt);
#ifdef CCR_GAME_130
  static int frames = 0; if (frames++ % 60 == 0) refresh_achievements();
  cut_title_tick(); cut_tick(pad_buttons, pad_y, dt);
#ifndef CCR_HOSTED
    puzzle_keyboard();
#endif
#endif
}
