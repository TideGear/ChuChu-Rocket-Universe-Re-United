// Additions to the game's own multiplayer screens: a LAN / Online switch and the hidden Share button for the host, and a
// Paste button beside the code entry. They are clones of buttons already on those screens. multiplayer.cpp does the work.
#include "game_ui.h"
#include "multiplayer.h"
#include <vector>

namespace {
constexpr u32 kInput = 0xd8, kIsHost = 0xa0;                                                                  // GameLobby.m_lobbyCodeInput, IsHost
Held g_lobby, g_pill, g_paste, g_share; bool g_decorate; MpOnline g_shown;
void* class_of(Obj o) { return *(void**)o; }
std::string managed(Obj s) { return s ? rt_utf8(std::wstring((wchar_t*)(s + 0x14), *(int*)(s + 0x10)).c_str()) : ""; }
bool flag(Obj page, u32 field) { Obj b = page ? *(Obj*)(page + field) : nullptr; return b && unbox<u8>(call(b, "get_Value")); }
bool online(MpOnline s) { return s == MpOnline::Opening || s == MpOnline::Ready || s == MpOnline::Manual; }
std::string code() { Obj p = g_lobby.get(); return p ? managed(call(*(Obj*)(p + kInput), "get_text")) : ""; }
void say(const char* title, const char* body, const char* corner = "") { ui_banner({731893675, ""}, corner, {0, title}, {0, body}, "icon_multiplayer_people"); }   // heading: "Play With Friends"

Obj deep(Obj t, const char* name) {                           // a descendant by name, the first in hierarchy order
  for (int i = 0, n = unbox<int>(call(t, "get_childCount")); i < n; i++) { Obj c = call(t, "GetChild", {&i}); if (name_of(c) == name) return c; if (Obj r = deep(c, name)) return r; } return nullptr;
}
Obj must(Obj t, const char* name) { Obj r = t ? deep(t, name) : nullptr; if (!r) rt_log("multiplayer: \"%s\" was not found", name); return r; }
// The originals' scripts start the entry animations, hide things by platform and gate them by page state. Clones run without them.
void strip(Obj go) {
  static auto cname = api<SV const char* (*)(void*)>("_il2cpp_class_get_name"); u8 no = 0, yes = 1; Obj a = call(go, "GetComponentsInternal", {type_of("UnityEngine", "MonoBehaviour"), &no, &no, &yes, &no, nullptr});
  for (u64 i = 0, n = a ? *(u64*)(a + 0x18) : 0; i < n; i++) { Obj c = ((Obj*)(a + 0x20))[i]; if (!alive(c)) continue; std::string_view k = cname(class_of(c)); if (k != "HLButton" && k != "Image" && k != "Touchable" && k != "AudioTrigger") scall("UnityEngine", "Object", "DestroyImmediate(UnityEngine.Object)", {c}); }
}
void label(Obj text_tr, const std::string& s) {
  Obj go = go_of(text_tr), l = component(go, "Hardlight.Localisation", "LocalisedUIString"), t = component(go, "RTLTMPro", "RTLTextMeshPro"); u8 off = 0; if (l) call(l, "set_enabled", {&off}); if (t) call(t, "set_text", {str(s)});
}
// Give a cloned button its own click action. A delegate is made for a real instance method, then pointed at native code.
void on_click(Obj button, SV void (*fn)(Obj, void*)) {
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static void* action = find_il2cpp_class("UnityEngine.Events", "UnityAction");
  Obj page = g_lobby.get(); void* m = method(class_of(page), "Action_ShareLobby", 0); void* ev = class_of(call(button, "get_OnClick")); Obj e = mk(ev), a = mk(action); invoke(ev, e, ".ctor", {}); invoke(action, a, ".ctor", {page, &m}); *(void**)(a + 0x10) = (void*)fn;
  call(e, "AddListener", {a}); call(button, "set_OnClick", {e});
}
Obj button_in(Obj t) { return component(go_of(t), "Hardlight.UI", "HLButton"); }
void link(Obj a, int dir, Obj b) { if (!a || !b) return; ((Obj*)(a + 0x30))[dir] = b; }  // HLNavigation: up, down, left, right
enum { Up, Down, LeftOf, RightOf };

bool to_clipboard(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); if (!OpenClipboard(nullptr)) return false; EmptyClipboard(); HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n * 2); bool ok = h;
  if (h) { MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, (wchar_t*)GlobalLock(h), n); GlobalUnlock(h); ok = SetClipboardData(CF_UNICODETEXT, h); if (!ok) GlobalFree(h); } CloseClipboard(); return ok;
}
std::string from_clipboard() {
  if (!OpenClipboard(nullptr)) return ""; std::string r; if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* p = (const wchar_t*)GlobalLock(h)) { std::wstring w(p, wcsnlen(p, std::min<size_t>(GlobalSize(h) / 2, 4096))); r = rt_utf8(w.c_str()); GlobalUnlock(h); } CloseClipboard(); return r;
}

SV void clicked_paste(Obj, void*) {
  Obj page = g_lobby.get(); if (!page) return; std::string c = mp_accept(from_clipboard()); rt_log("multiplayer: paste %s", c.empty() ? "found no invite" : "accepted");
  if (c.empty()) return say("No invite found", "Copy the invite your friend sent you, then press Paste."); call(*(Obj*)(page + kInput), "set_text", {str(c)}); call(page, "Action_EnterLobby");
}
SV void clicked_pill(Obj, void*) { mp_online(!online(mp_state())); }

void draw_pill(Obj pill, bool online) {                       // the original has one drawing for each side
  Obj l = must(pill, "[Image] Toggle Free For All"), r = must(pill, "[Image] Toggle Teams"); if (!l || !r) return; show(go_of(l), !online); show(go_of(r), online);
  for (Obj side : {l, r}) {
    if (Obj t = deep(side, "[Text - RTLTMP] Free For All")) { place(t, {{0, 0}, {.5f, 1}, {0, 0}, {-24, 0}, kMid}); label(t, "LAN"); }
    if (Obj t = deep(side, "[Text - RTLTMP] Teams")) { place(t, {{.5f, 0}, {1, 1}, {0, 0}, {-24, 0}, kMid}); label(t, "ONLINE"); }
  }
}
void decorate(Obj page) {
  Obj root = tr_of(go_of(page)); if (alive(g_paste.get())) return;
  // Join: the explanation moves left to make room under the Join button.
  Obj panel = must(root, "[Container] [Perspective] Join/Create game"), info = panel ? must(panel, "[Text - RTLTMP] [5. scriptAnim] Enter Code Info") : nullptr, quick = must(root, "[Button] [9. scriptAnim] Quick Match"), join = must(root, "[Button] Join Lobby"), create = must(root, "[Button] [7. scriptAnim] Create a Game");
  if (info && quick && join && create) {
    V2 at{-106, -254}, size{-332, 152}; call(info, "set_anchoredPosition", {&at}); call(info, "set_sizeDelta", {&size});
    Obj b = clone(go_of(quick), panel); strip(go_of(b)); place(b, {{1, 1}, {1, 1}, {-146, -328}, {206, 92}, kMid}); V3 one{1, 1, 1}; call(b, "set_localScale", {&one}); if (Obj t = deep(b, "[Text - RTLTMP] Quick Match")) label(t, "PASTE");
    Obj hb = button_in(b); on_click(hb, clicked_paste); g_paste.set(b); link(hb, Up, button_in(join)); link(hb, Down, button_in(create)); link(button_in(join), Down, hb); link(button_in(create), Up, hb);
  }
  // Host: the switch goes beside the Share Game title, and the phone version's Share button comes back.
  Obj area = must(root, "[Container] [AB] Lobby Code"), mode = must(root, "[Container] Mode Toggle"), share = must(root, "[Button] Share Code"), digits = area ? must(area, "[Container] Digits") : nullptr, cpu = must(root, "[Button] CPU Toggle"), left = must(root, "[Button] Left Map Pack"), right = must(root, "[Button] Right Map Pack");
  if (area && mode && share && digits && cpu) {
    Obj p = clone(go_of(mode), area); strip(go_of(p)); place(p, {{0, 1}, {0, 1}, {680, -93}, {412, 72}, kMid}); show(go_of(p), true); Obj hb = button_in(must(p, "[Button] Mode Toggle")); on_click(hb, clicked_pill); g_pill.set(p); draw_pill(p, online(g_shown));
    strip(go_of(share)); g_share.set(share); V2 d{321, -84}; strip(go_of(digits)); call(digits, "set_anchoredPosition", {&d}); Obj sb = button_in(share), cb = button_in(cpu);
    link(hb, Up, nullptr); link(hb, Down, sb); link(hb, RightOf, cb); link(cb, LeftOf, hb); link(sb, Up, hb); link(sb, RightOf, cb); if (left && right) { link(sb, Down, button_in(right)); link(button_in(left), Up, sb); link(button_in(right), Up, sb); }
  }
}
} // namespace

// GameLobby.OnShow calls LobbyBase.OnShow first.
extern "C" __declspec(dllexport) SV void ccr_lobby_show(Obj page, void* parameters, void* m) {
  game<SV void (*)(Obj, void*, void*)>(0x2db5b0)(page, parameters, m); if (getenv("CCR_LAN")) return; g_lobby.set(page); g_decorate = true;
}
// The end of GameLobby.Action_ShareLobby: the phone's share sheet. m_text already holds the translated message with the code.
extern "C" __declspec(dllexport) SV void ccr_lobby_share(Obj sheet, int, void*) {
  std::string text = managed(*(Obj*)(sheet + 0x18)), c = code(), invite = mp_invite(c); size_t i = c.empty() ? std::string::npos : text.rfind(c); if (!invite.empty() && i != std::string::npos) text.replace(i, c.size(), invite);
  if (!to_clipboard(text)) return say("Could not copy", "Another program is using the clipboard. Try again.");
  say("Invite copied", invite.empty() ? "Friends on this network can also type the four letters." : mp_state() == MpOnline::Manual ? "First forward TCP port 27891 to this PC on your router." : "Send it to a friend. They press Paste to join."); 
}

void mp_ui_tick() {
  if (mp_take_host_left()) say("Host left", "The host closed the lobby.");
  Obj page = g_lobby.get(); if (!page) return; if (g_decorate) { g_decorate = false; decorate(page); }
  bool host = flag(page, kIsHost); for (Held* h : {&g_pill, &g_share}) if (Obj t = h->get()) { Obj go = go_of(t); if ((bool)unbox<u8>(call(go, "get_activeSelf")) != host) show(go, host); }
  MpOnline s = mp_state(); if (s == g_shown) return; g_shown = s; if (Obj p = g_pill.get()) draw_pill(p, online(s));
  switch (s) {
    case MpOnline::Opening: say("Going online", "Asking your router to let your friends in..."); break;
    case MpOnline::Ready: say("You are online", "Press Share to copy an invite for your friends."); break;
    case MpOnline::Manual: say("One more step", "Forward TCP port 27891 to this PC on your router, then press Share."); break;
    case MpOnline::Blocked: say("Friends can't reach you", "Your provider shares one address between homes. Let a friend host."); break;
    case MpOnline::Failed: say("Could not go online", "Check your internet connection and try again."); break;
    default: break;
  }
}
