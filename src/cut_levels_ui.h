// The Cut Levels page of game version 1.3.0: a button on the title screen and a list of the levels that tools/cut_import.py added from the
// player's own Mac 1.2.1 copy. Part of achievements_ui.cpp, whose page uses the same unused Settings screen. Without added levels
// there is no button.
//
// The importer leaves the list in the game's asset catalogue, as an entry "cut_levels" whose assets are named "cut|<level>" with
// the path "<mode><r or ->|<title>". r: repaired, so more than its title was changed.
#pragma once
#include "multiplayer.h"
#include <vector>

namespace {
struct CutLevel { std::string name, title; bool repaired; };
enum { kPuzzle, kChallenge, kBattle, kBoss, kModes };
const char* const kModeNames[kModes] = {"Puzzles", "Challenges", "Battles", "Boss Battles"};
std::vector<CutLevel> g_cut[kModes];

constexpr int kColumns = 2, kCards = 16;                      // cards are reused while the list scrolls
constexpr float kCutTop = 190, kCutBottom = 136, kCutSide = 92, kCutCard = 118, kCutGap = 20, kCutBar = 22;
struct CutPage {
  Held root, view, cards, track, thumb, tab[kModes], tab_text[kModes], card[kCards], title[kCards], name[kCards], glow[kCards], mark[kCards];
  int shown[kCards];
  float scroll = 0, target = 0, max = 0, height = 1;
  int mode = 0, chosen = 0, at[kModes] = {};
  bool down = false, dragged = false, keys = false, held = false;
  V2 press{}, last{};
  float repeat = 0;
} g_list;

Obj field(Obj o, int at) { return o ? *reinterpret_cast<Obj*>(o + at) : nullptr; }

// Reads the list once the catalogue is there. True when there is anything to play.
bool cut_load() {
  static bool done = false, any = false;
  if (done) return any;
  Obj manager = nullptr;
  each_loaded("Hardlight", "AssetManager", [&](Obj o) { manager = o; return true; });
  Obj catalogue = field(manager, 0x28), bundles = field(catalogue, 0x18);                    // m_assetBundleCatalogue, m_bundleLookup
  if (!bundles || !unbox<int>(call(bundles, "get_Count"))) return false;
  done = true;
  Obj key = str("cut_levels");
  if (!unbox<u8>(call(bundles, "ContainsKey", {key}))) return false;
  Obj table = field(field(call(bundles, "get_Item", {key}), 0x58), 0x10);                     // AssetBundleInfo.AssetLookup.AssetLookup
  Obj entries = field(table, 0x18);
  for (int i = 0, n = table ? *reinterpret_cast<int*>(table + 0x20) : 0; entries && i < n; i++) {
    Obj info = *reinterpret_cast<Obj*>(entries + 0x20 + 24 * i + 16);                         // Entry: hash, next, key, value
    std::string id = utf8(field(info, 0x10)), what = utf8(field(info, 0x18));
    if (!id.starts_with("cut|") || what.size() < 3 || what[2] != '|' || what[0] < '0' || what[0] >= '0' + kModes) continue;
    g_cut[what[0] - '0'].push_back({id.substr(4), what.substr(3), what[1] == 'r'});
    any = true;
  }
  auto order = [](const std::string& s) {                     // ignores case, and puts 3 before 10
    std::string out;
    for (size_t i = 0; i < s.size();) {
      size_t n = 0;
      while (i + n < s.size() && isdigit(static_cast<u8>(s[i + n]))) n++;
      if (n) out += std::string(n < 8 ? 8 - n : 0, '0') + s.substr(i, n), i += n;
      else out += static_cast<char>(tolower(static_cast<u8>(s[i++])));
    }
    return out;
  };
  for (auto& list : g_cut) std::sort(list.begin(), list.end(), [&](const CutLevel& a, const CutLevel& b) { return std::pair(order(a.title), a.name) < std::pair(order(b.title), b.name); });
  rt_log("cut levels: %d puzzles, %d challenges, %d battles, %d boss battles", (int)g_cut[0].size(), (int)g_cut[1].size(), (int)g_cut[2].size(), (int)g_cut[3].size());
  return any;
}

Obj app_flow() {
  static Held h;
  if (Obj o = h.get()) return o;
  Obj r = nullptr;
  each_loaded("", "AppFlow", [&](Obj o) { r = o; return true; });
  h.set(r);
  return r;
}
bool in_menus() { Obj f = app_flow(); return f && *reinterpret_cast<int*>(f + 0x38) == 4; }      // m_currentState == InFrontend

void set_text(Obj transform, const std::string& s) {
  Obj go = go_of(transform), t = component(go, "RTLTMPro", "RTLTextMeshPro");
  if (!t) t = component(go, "TMPro", "TextMeshProUGUI");
  if (t) call(t, "set_text", {str(s)});
}
void tint(Obj transform, Col c) { if (Obj im = component(go_of(transform), "UnityEngine.UI", "Image")) call(im, "set_color", {&c}); }

void cut_mode(int mode) {
  CutPage& p = g_list;
  p.at[p.mode] = p.chosen;
  p.mode = mode;
  p.chosen = p.at[mode];
  p.keys = false;
  p.scroll = p.target = 0;
  for (int& s : p.shown) s = -1;
  for (int i = 0; i < kModes; i++)
    if (Obj t = p.tab[i].get()) tint(t, i == mode ? Col{1, .55f, .10f, 1} : Col{.80f, .52f, .30f, .55f});
}

void cut_build(Obj screen, Obj settings) {
  CutPage& p = g_list;
  if (Obj old = p.root.get()) destroy(go_of(old));
  const std::string toggle = std::string(kButtons) + "[Container] Settings Toggles/[Container] [scriptAnim 0.20] Music Toggle/";
  Obj base = find(settings, (toggle + "[Image] Base").c_str()), head_text = find(settings, (toggle + "[Text - RTLTMP] Music").c_str());
  Obj body_text = find(screen, "[Text - RTLTMP] [scriptAnim 0.2] Support Text");
  if (!base || !head_text || !body_text) return;
  Style head = style_of(component(go_of(head_text), "RTLTMPro", "RTLTextMeshPro")), body = style_of(component(go_of(body_text), "RTLTMPro", "RTLTextMeshPro"));
  Obj root = node(screen, "Cut Levels", {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid});

  for (int i = 0; i < kModes; i++) {
    float x = (float)i / kModes;
    Obj row = i ? call(p.tab[0].get(), "get_parent") : node(root, "Tabs", {{0, 1}, {1, 1}, {0, -128}, {-2 * kCutSide, 84}, kMid});
    Obj tab = image(row, "panel_round_20px", {{x, 0}, {x + 1.f / kModes, 1}, {0, 0}, {-kCutGap, 0}, kMid}, {1, 1, 1, 1}, true);
    text(tab, {{0, 0}, {1, 1}, {0, 0}, {-24, 0}, kMid}, head, 44, 20, Center, false, 0, std::string(kModeNames[i]) + "  " + std::to_string(g_cut[i].size()));
    p.tab[i].set(tab);
  }
  const char* const notes[] = {"Some still cannot be completed. Your progress is not changed.",
                               "Unused and unfinished levels from Mac version 1.2.1. Repaired ones have only the changes needed to make them run."};
  for (int i = 0; i < 2; i++) text(root, {{0, 0}, {1, 0}, {0, 32.f + 44 * i}, {-2 * kCutSide, 44}, {.5f, 0}}, body, 34, 18, Center, false, 0, notes[i]);

  Obj view = node(root, "View", {{0, 0}, {1, 1}, {0, (kCutBottom - kCutTop) / 2}, {-2 * kCutSide, -(kCutTop + kCutBottom)}, kMid});
  add(go_of(view), "UnityEngine.UI", "Image");
  u8 hidden = 0;
  call(add(go_of(view), "UnityEngine.UI", "Mask"), "set_showMaskGraphic", {&hidden});
  Obj cards = node(view, "Cards", {{0, 1}, {1, 1}, {-(kCutBar + kCutGap) / 2, 0}, {-(kCutBar + kCutGap), 0}, {.5f, 1}});
  for (int i = 0; i < kCards; i++) {
    float x = (float)(i % kColumns) / kColumns;
    Obj card = node(cards, "Card", {{x, 1}, {x + 1.f / kColumns, 1}, {0, 0}, {-kCutGap, kCutCard}, {.5f, 1}});
    Obj glow = image(card, "panel_round_20px", {{0, 0}, {1, 1}, {0, 0}, {14, 14}, kMid}, {1, .55f, .10f, 1}, true);
    clone(go_of(base), card);
    p.glow[i].set(glow);
    p.title[i].set(text(card, {{0, 1}, {1, 1}, {0, -12}, {-60, 56}, {.5f, 1}}, head, 44, 22, Left, false, 0, " "));
    p.name[i].set(text(card, {{0, 0}, {1, 0}, {-80, 12}, {-220, 36}, {.5f, 0}}, body, 28, 16, Left, false, 0, " "));
    Obj mark = image(card, "panel_round_20px", {{1, 0}, {1, 0}, {-22, 14}, {170, 40}, {1, 0}}, {1, .80f, .16f, 1}, true);
    text(mark, {{0, 0}, {1, 1}, {0, 0}, {-16, 0}, kMid}, head, 26, 14, Center, false, 0, "Repaired");
    p.mark[i].set(mark);
    p.card[i].set(card);
  }
  Obj track = image(view, "panel_round_8px", {{1, 0}, {1, 1}, {0, 0}, {kCutBar, -2 * kCutGap}, {1, .5f}}, {.80f, .52f, .30f, .45f}, true);
  p.thumb.set(image(track, "panel_round_8px", {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid}, {1, .55f, .10f, 1}, true));
  p.track.set(track);
  p.view.set(view);
  p.cards.set(cards);
  p.root.set(root);
  p.down = p.held = true;                                      // the press that opened the page does not count here
  cut_mode(p.mode);
}
bool cut_visible() { Obj r = g_list.root.get(); return r && unbox<u8>(call(go_of(r), "get_activeInHierarchy")); }

// Where a point of the screen is within a RectTransform, measured from its lower left corner. False when it is outside.
bool inside(Obj rect, V2 screen, V2& out) {
  Obj canvas = alive(rect) ? call(rect, "GetComponentInParent(System.Type)", {type_of("UnityEngine", "Canvas")}) : nullptr;
  if (!alive(canvas)) return false;
  Obj camera = call(call(canvas, "get_rootCanvas"), "get_worldCamera");
  V2 local{};
  if (!unbox<u8>(scall("UnityEngine", "RectTransformUtility", "ScreenPointToLocalPointInRectangle", {rect, &screen, alive(camera) ? camera : nullptr, &local}))) return false;
  struct Rect { float x, y, w, h; } r = unbox<Rect>(call(rect, "get_rect"));
  out = {local.x - r.x, local.y - r.y};
  return out.x >= 0 && out.y >= 0 && out.x < r.w && out.y < r.h;
}

void cut_play() {
  auto& list = g_cut[g_list.mode];
  if (g_list.chosen >= (int)list.size()) return;
  const CutLevel& level = list[g_list.chosen];
  rt_log("cut levels: %s chosen", level.name.c_str());
  if (g_list.mode == kBattle) {
    if (!mp_get_server().empty()) return ui_banner({731893675, ""}, "", {0, "Not on a dedicated server"}, {0, "Clear the server in Multiplayer to play cut battles."}, "icon_multiplayer_people");
    mp_play_level(level.name);
    return ui_banner({731893675, ""}, "", {0, level.title}, {0, "Now open Multiplayer, Create a Game and play against CPUs."}, "icon_multiplayer_people");
  }
  Obj flow = app_flow();
  if (!flow || !in_menus()) return;
  int node = 0;                                                // no place in the story
  call(flow, "LoadGame", {str(level.name), &node});
}

void cut_tick(unsigned pad, float pad_y, float dt) {
  if (!cut_visible()) return;
  CutPage& p = g_list;
  auto& list = g_cut[p.mode];
  int count = (int)list.size(), lines = (count + kColumns - 1) / kColumns;
  constexpr float step = kCutCard + kCutGap;
  struct Rect { float x, y, w, h; };
  p.height = std::max(1.f, unbox<Rect>(call(p.view.get(), "get_rect")).h);
  p.max = std::max(0.f, lines * step + kCutGap - p.height);
  if (Obj events = scall("UnityEngine.EventSystems", "EventSystem", "get_current"))              // or Enter would also press the Back button
    if (alive(call(events, "get_currentSelectedGameObject"))) call(events, "SetSelectedGameObject(UnityEngine.GameObject)", {nullptr});

  // Keys and controllers move the chosen card, which the list then follows.
  auto key = [](int k) { return unbox<u8>(scall("UnityEngine", "Input", "GetKey(UnityEngine.KeyCode)", {&k})) != 0; };
  int dy = (key(274) || key(115) || pad & 2 || pad_y < -.5f) - (key(273) || key(119) || pad & 1 || pad_y > .5f);
  int dx = (key(275) || key(100) || pad & 8) - (key(276) || key(97) || pad & 4);
  int page = key(281) - key(280), turn = (key(101) || pad & 0x200) - (key(113) || pad & 0x100);  // Page Down/Up; E/Q or the shoulder buttons
  bool play = key(13) || key(271) || key(32) || pad & 0x1000 || key(330), any = dx || dy || page || turn || play;
  if (!any) p.held = false, p.repeat = 0;
  else if (!p.held || (!play && !turn && (p.repeat -= dt) <= 0)) {
    p.repeat = p.held ? .09f : .4f;
    p.held = true;
    if (turn) return cut_mode((p.mode + turn + kModes) % kModes);
    if (!p.keys) {                                             // the first press shows the choice, within what is on screen
      p.keys = true;
      int first = (int)ceilf((p.target - kCutGap) / step), last = (int)((p.target + p.height) / step) - 1;
      if (p.chosen / kColumns < first || p.chosen / kColumns > last) p.chosen = std::max(0, first) * kColumns;
      play = false;
    } else if (!play) {
      int next = p.chosen + dx + (dy + page * 5) * kColumns;
      if (page) next = std::clamp(next, 0, count - 1);
      if (dy > 0 && next >= count && p.chosen / kColumns < lines - 1) next = count - 1;
      if (next >= 0 && next < count) p.chosen = next;
    }
    float top = p.chosen / kColumns * step;
    p.target = std::clamp(p.target, top + kCutGap + step - p.height, top);
    if (play) return cut_play();
  }

  // The mouse or a finger: drag or turn the wheel to scroll, tap to play.
  p.target -= unbox<V2>(scall("UnityEngine", "Input", "get_mouseScrollDelta")).y * 120;
  int left = 0;
  bool down = unbox<u8>(scall("UnityEngine", "Input", "GetMouseButton", {&left})) != 0, released = p.down && !down;
  V3 mouse = unbox<V3>(scall("UnityEngine", "Input", "get_mousePosition"));
  V2 now{mouse.x, mouse.y}, at{};
  float unit = 2436.f / std::max(1, unbox<int>(scall("UnityEngine", "Screen", "get_width"), 1280));
  if (down && !p.down) p.press = p.last = now, p.dragged = false;
  if (down && fabsf(now.y - p.press.y) * unit > 24) p.dragged = true;
  if (down && p.dragged) p.target += (now.y - p.last.y) * unit;
  p.last = now;
  p.down = down;
  p.target = std::clamp(p.target, 0.f, p.max);
  p.scroll += (p.target - p.scroll) * std::min(1.f, dt * 18);
  int over = -1;
  if (Obj cards = p.cards.get(); cards && inside(p.view.get(), now, at)) {
    float y = p.height - at.y + p.scroll - kCutGap, width = unbox<Rect>(call(cards, "get_rect")).w;
    int line = (int)floorf(y / step), column = (int)(at.x / (width / kColumns)), i = line * kColumns + column;
    if (y >= 0 && y - line * step < kCutCard && column < kColumns && i < count) over = i;
  }
  static V2 before{};
  if (fabsf(now.x - before.x) + fabsf(now.y - before.y) > 2) p.keys = false;
  before = now;
  if (released && !p.dragged && p.press.x != 0) {
    for (int i = 0; i < kModes; i++) if (inside(p.tab[i].get(), now, at)) return cut_mode(i);
    if (over >= 0) { p.chosen = over; return cut_play(); }
  }
#ifdef CCR_HOSTED
  if (!down) over = -1;                                        // a finger that is not there points at nothing
#endif

  // Place the cards over the lines that can be seen, and fill those that changed.
  int first = std::max(0, (int)((p.scroll - kCutGap) / step)) * kColumns;
  for (int k = 0; k < kCards; k++) {
    int i = first + (k - first % kCards + kCards) % kCards;     // a card keeps its level while it stays in sight
    Obj card = p.card[k].get();
    if (!card) return;
    bool lit = i < count && (p.keys ? i == p.chosen : i == over && !p.dragged);
    if (i < count) { V2 pos{0, p.scroll - kCutGap - i / kColumns * step}; call(card, "set_anchoredPosition", {&pos}); }
    if (Obj glow = p.glow[k].get()) show(go_of(glow), lit);
    if (p.shown[k] == i) continue;
    p.shown[k] = i;
    show(go_of(card), i < count);
    if (i >= count) continue;
    if (Obj t = p.title[k].get()) set_text(t, list[i].title);
    if (Obj t = p.name[k].get()) set_text(t, list[i].title == list[i].name ? "" : list[i].name);
    if (Obj t = p.mark[k].get()) show(go_of(t), list[i].repaired);
  }
  float all = p.height + p.max;
  V2 lo{0, 1 - (p.scroll + p.height) / all}, hi{1, 1 - p.scroll / all};
  if (Obj t = p.track.get()) show(go_of(t), p.max > 0);
  if (Obj t = p.thumb.get()) { call(t, "set_anchorMin", {&lo}); call(t, "set_anchorMax", {&hi}); }
}

// The way in: a button on the title screen, below Multiplayer, made from a copy of Story Mode's. It opens the Settings
// dialog, which supplies the panel, and turns it to this page at once.
struct Title { Held splash, button, like; bool opening = false, closing = false, direct = false; } g_title;
void open_page(bool cut);
Obj settings_page() {
  Obj r = nullptr;
  each_loaded("Hardlight.UI", "SettingsPage", [&](Obj p) { if (!field(p, at::kMachine) || !unbox<u8>(call(go_of(p), "get_activeInHierarchy"))) return false; r = p; return true; });
  return r;
}
SV void clicked_cut_levels(Obj, void*) {
  if (Obj splash = g_title.splash.get()) { g_title.opening = true; call(splash, "Action_OnSettings"); }
}
void cut_icon(Obj button, const char* part, const char* name, V2 size) {
  Obj t = deep(button, part), im = t ? component(go_of(t), "UnityEngine.UI", "Image") : nullptr;
  if (im) { call(im, "set_sprite", {sprite(name)}); call(t, "set_sizeDelta", {&size}); }
}
void cut_title_button(Obj splash) {
  Obj row = deep(tr_of(go_of(splash)), "[H.Layout] Buttons"), story = row ? deep(row, "[Button] [scriptAnim 0.50] Play") : nullptr, multi = row ? deep(row, "[Button] [scriptAnim 0.60] Multiplayer") : nullptr;
  if (!story || !multi || !cut_load()) return;
  Obj quit = deep(row, "[Button] [scriptAnim 0.70] Quit"), mine = clone(go_of(story), call(row, "get_parent"));
  if (!mine) return;
  strip(go_of(mine));
  call(mine, "set_name", {str("[Button] Cut Levels")});
  struct Rect { float x, y, w, h; } size = unbox<Rect>(call(story, "get_rect"));
  V3 middle = unbox<V3>(call(row, "get_localPosition"));
  middle.y += 64;  // Leave more room below the second row when Cut Levels is available.
  call(row, "set_localPosition", {&middle});
  middle.y -= 178;
  place(mine, {kMid, kMid, {0, 0}, {size.w, size.h}, kMid});
  call(mine, "set_localPosition", {&middle});
  cut_icon(mine, "[Image] Rocket Foreground Icon", "icon_puzzle_mode", {80, 74});
  cut_icon(mine, "[Image] Button Background Icon", "bg_rock_1", {130, 74});
  Obj b = button_in(mine);
  on_click(splash, "Action_OnSettings", b, clicked_cut_levels);
  for (int d : {Up, Down, LeftOf, RightOf}) reinterpret_cast<Obj*>(b + 0x30)[d] = nullptr;
  link(b, Up, button_in(multi));
  for (Obj above : {story, multi, quit}) if (above) link(button_in(above), Down, b);
  g_title.button.set(mine);
  g_title.like.set(multi);
}
void cut_title_tick() {
  static int frames = 0;
  Title& t = g_title;
  Obj mine = t.button.get(), like = t.like.get();
  if (mine && like) {                                          // comes and goes with its neighbour
    static int checks = 0;                                     // the game can still put Story Mode's words back while it starts
    if (Obj l = checks++ % 30 ? nullptr : deep(mine, "[Text] Button Label")) label(l, "Cut Levels");
    V3 scale = unbox<V3>(call(like, "get_localScale"), {1, 1, 1});
    call(mine, "set_localScale", {&scale});
    show(go_of(mine), unbox<u8>(call(go_of(like), "get_activeSelf")));
  } else if (frames++ % 15 == 0 && in_menus()) {
    Obj splash = nullptr;
    each_loaded("Hardlight.UI", "SplashOverlay", [&](Obj o) { if (!unbox<u8>(call(go_of(o), "get_activeInHierarchy"))) return false; splash = o; return true; });
    t.splash.set(splash);
    if (splash) cut_title_button(splash);
  }
  if (t.opening && settings_page()) { t.opening = false; t.direct = true; open_page(true); }
  if (t.closing) { t.closing = false; if (Obj p = settings_page()) call(p, "Action_OnBack"); }
}
} // namespace
