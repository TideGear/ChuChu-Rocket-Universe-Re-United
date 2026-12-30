// Additions to the game's own multiplayer screens: separate LAN and ONLINE UI on both the Join
// and Host sides, cloned from existing buttons/boxes already on those screens. multiplayer.cpp does the work.
#include "game_ui.h"
#include "multiplayer.h"
#include <vector>

namespace {
constexpr u32 kInLobby = 0x80, kIsHost = 0xa0, kInput = 0xd8;                                                  // GameLobby.InLobby, IsHost, m_lobbyCodeInput
Held g_lobby;
Held g_join_pill, g_join_digits, g_join_btn, g_join_online_box, g_paste, g_server_btn, g_name_btn, g_join_info;
Held g_pill, g_host_digits, g_host_online_box, g_share, g_host_header;
bool g_decorate, g_join_online, g_join_typing, g_join_dirty = true, g_server_dirty = true, g_name_dirty = true;
MpOnline g_shown;
std::string g_guest_invite_shown, g_guest_typed, g_server_shown, g_name_shown, g_host_text_shown;

void* class_of(Obj o) { return *(void**)o; }
std::string managed(Obj s) { return s ? rt_utf8(std::wstring((wchar_t*)(s + 0x14), *(int*)(s + 0x10)).c_str()) : ""; }
bool flag(Obj page, u32 field) { Obj b = page ? *(Obj*)(page + field) : nullptr; return b && unbox<u8>(call(b, "get_Value")); }
bool online(MpOnline s) { return s == MpOnline::Opening || s == MpOnline::Ready || s == MpOnline::Manual; }
std::string code() { Obj p = g_lobby.get(); return p ? managed(call(*(Obj*)(p + kInput), "get_text")) : ""; }
void say(const char* title, const char* body, const char* corner = "") { ui_banner({731893675, ""}, corner, {0, title}, {0, body}, "icon_multiplayer_people"); }   // heading: "Play With Friends"

std::string format_invite_two_lines(const std::string& inv) {
  if (inv.size() == 32 && inv[18] == '-') { std::string out = inv; out[18] = '\n'; return out; }
  return inv;
}

Obj deep(Obj t, const char* name) {                           // a descendant by name, the first in hierarchy order
  for (int i = 0, n = unbox<int>(call(t, "get_childCount")); i < n; i++) { Obj c = call(t, "GetChild", {&i}); if (name_of(c) == name) return c; if (Obj r = deep(c, name)) return r; } return nullptr;
}
Obj must(Obj t, const char* name) { Obj r = t ? deep(t, name) : nullptr; if (!r) rt_log("multiplayer: \"%s\" was not found", name); return r; }
// The originals' scripts start the entry animations, hide things by platform and gate them by page state. Clones run without them.
void strip(Obj go) {
  static auto cname = api<SV const char* (*)(void*)>("_il2cpp_class_get_name"); u8 no = 0, yes = 1; Obj a = call(go, "GetComponentsInternal", {type_of("UnityEngine", "MonoBehaviour"), &no, &no, &yes, &no, nullptr});
  for (u64 i = 0, n = a ? *(u64*)(a + 0x18) : 0; i < n; i++) {
    Obj c = ((Obj*)(a + 0x20))[i]; if (!alive(c)) continue; std::string_view k = cname(class_of(c));
    if (k != "HLButton" && k != "Image" && k != "Touchable" && k != "AudioTrigger" && k != "RTLTextMeshPro" && k != "TextMeshProUGUI" && k != "TMP_SubMeshUI")
      scall("UnityEngine", "Object", "DestroyImmediate(UnityEngine.Object)", {c});
  }
}
void label(Obj text_tr, const std::string& s) {
  Obj go = go_of(text_tr), l = component(go, "Hardlight.Localisation", "LocalisedUIString"), t = component(go, "RTLTMPro", "RTLTextMeshPro"); u8 off = 0; if (l) call(l, "set_enabled", {&off}); if (t) call(t, "set_text", {str(s)});
}
void setup_readout(Obj text_tr, const std::string& s, float min_sz = 16.f, float max_sz = 30.f) {
  if (!alive(text_tr)) return; Obj go = go_of(text_tr), l = component(go, "Hardlight.Localisation", "LocalisedUIString"), t = component(go, "RTLTMPro", "RTLTextMeshPro"); u8 off = 0, on = 1; int center = Center;
  if (l) call(l, "set_enabled", {&off}); if (!t) return;
  call(t, "set_enableAutoSizing", {&on}); call(t, "set_fontSizeMin", {&min_sz}); call(t, "set_fontSizeMax", {&max_sz}); call(t, "set_enableWordWrapping", {&on}); call(t, "set_alignment", {&center}); call(t, "set_text", {str(s)});
}
void make_single_readout_box(Obj box, bool is_button) {
  if (!alive(box)) return; Obj container = is_button ? deep(box, "Scale Root: Digits") : box; if (!alive(container)) container = box;
  Obj d1 = nullptr;
  for (int i = unbox<int>(call(container, "get_childCount")) - 1; i >= 0; i--) {
    Obj c = call(container, "GetChild", {&i}); if (!alive(c)) continue; std::string n = name_of(c);
    if (n.find("Digit 2") != std::string::npos || n.find("Digit 3") != std::string::npos || n.find("Digit 4") != std::string::npos || n.find("Digit Dot") != std::string::npos || n.find("InvisibleInput") != std::string::npos)
      scall("UnityEngine", "Object", "DestroyImmediate(UnityEngine.Object)", {go_of(c)});
    else if (!d1 && n.find("Digit 1") != std::string::npos) d1 = c;
  }
  if (d1) { place(d1, {{0, 0}, {1, 1}, {0, 0}, {-28, -14}, kMid}); if (Obj inner = deep(d1, "[Text - RTLTMP] Digit 1")) place(inner, {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid}); }
}
Obj readout_text_in(Obj box) { if (!alive(box)) return nullptr; Obj t = deep(box, "[Text - RTLTMP] Digit 1"); return t ? t : deep(box, "Digit 1"); }

// Give a cloned button its own click action. A delegate is made for a real instance method, then pointed at native code.
void on_click(Obj button, SV void (*fn)(Obj, void*)) {
  static auto mk = api<SV Obj (*)(void*)>("_il2cpp_object_new"); static void* action = find_il2cpp_class("UnityEngine.Events", "UnityAction");
  Obj page = g_lobby.get(); void* m = method(class_of(page), "Action_ShareLobby", 0); void* ev = class_of(call(button, "get_OnClick")); Obj e = mk(ev), a = mk(action); invoke(ev, e, ".ctor", {}); invoke(action, a, ".ctor", {page, &m}); *(void**)(a + 0x10) = (void*)fn;
  call(e, "AddListener", {a}); call(button, "set_OnClick", {e});
  u8 yes = 1; call(button, "set_Interactable", {&yes});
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

void submit_invite(const std::string& raw) {
  Obj page = g_lobby.get(); if (!page) return; std::string c = mp_accept(raw); rt_log("multiplayer: invite %s", c.empty() ? "invalid" : "accepted");
  if (c.empty()) { g_guest_invite_shown = "Invalid invite\nClick to retry or PASTE"; g_join_typing = false; g_join_dirty = true; return say("No invite found", "Type or copy the invite your friend sent you, then press Paste."); }
  std::string shown = raw;
  for (size_t i = 0; i + 32 <= shown.size(); i++) if (shown[i + 4] == '-' && shown[i + 11] == '-' && shown[i + 18] == '-' && shown[i + 25] == '-') { shown = shown.substr(i, 32); break; }
  g_guest_typed = (shown.size() == 32) ? shown : c; g_guest_invite_shown = format_invite_two_lines(g_guest_typed); g_join_typing = false; g_join_dirty = true;
  call(*(Obj*)(page + kInput), "set_text", {str(c)}); call(page, "Action_EnterLobby");
}
void tuck_sparkle(Obj btn_tr) {
  if (!alive(btn_tr)) return;
  for (int i = 0, n = unbox<int>(call(btn_tr, "get_childCount")); i < n; ++i) {
    Obj c = call(btn_tr, "GetChild", {&i}); if (!alive(c)) continue;
    std::string nm = name_of(c);
    if (nm.find("Star") != std::string::npos) {
      V2 anc{0, 1}, piv{.5f, .5f}, pos{18, -10};
      call(c, "set_anchorMin", {&anc}); call(c, "set_anchorMax", {&anc}); call(c, "set_pivot", {&piv}); call(c, "set_anchoredPosition", {&pos});
      V3 sc{.68f, .68f, 1.f}; call(c, "set_localScale", {&sc});
    } else tuck_sparkle(c);
  }
}

struct PromptCtx { const wchar_t* title; const wchar_t* prompt; const wchar_t* save_lbl; const wchar_t* clear_lbl; std::wstring text; int max_len; };
static INT_PTR CALLBACK prompt_dlg_proc(HWND hd, UINT msg, WPARAM wp, LPARAM lp) {
  constexpr int kEdit = 101, kClear = 102, kPrompt = 103;
  if (msg == WM_INITDIALOG) {
    auto* ctx = (PromptCtx*)lp; SetWindowLongPtrW(hd, GWLP_USERDATA, (LONG_PTR)ctx);
    SetWindowTextW(hd, ctx->title); SetDlgItemTextW(hd, kPrompt, ctx->prompt);
    SetDlgItemTextW(hd, IDOK, ctx->save_lbl); SetDlgItemTextW(hd, kClear, ctx->clear_lbl);
    SendDlgItemMessageW(hd, kEdit, EM_LIMITTEXT, ctx->max_len, 0);
    SetDlgItemTextW(hd, kEdit, ctx->text.c_str());
    SendDlgItemMessageW(hd, kEdit, EM_SETSEL, 0, -1);
    SetFocus(GetDlgItem(hd, kEdit));
    return FALSE;
  }
  if (msg == WM_COMMAND) {
    auto* ctx = (PromptCtx*)GetWindowLongPtrW(hd, GWLP_USERDATA);
    WORD id = LOWORD(wp);
    if (id == IDOK && ctx) {
      wchar_t buf[256] = {}; GetDlgItemTextW(hd, kEdit, buf, 255); ctx->text = buf; EndDialog(hd, 1); return TRUE;
    }
    if (id == kClear && ctx) { ctx->text.clear(); EndDialog(hd, 2); return TRUE; }
    if (id == IDCANCEL) { EndDialog(hd, 0); return TRUE; }
  }
  return FALSE;
}
int win_prompt_dialog(const wchar_t* title, const wchar_t* prompt, const std::string& initial, const wchar_t* save_lbl, const wchar_t* clear_lbl, int max_len, std::string& out) {
  int wn = MultiByteToWideChar(CP_UTF8, 0, initial.c_str(), -1, nullptr, 0);
  std::wstring winit(wn > 0 ? wn - 1 : 0, L'\0');
  if (wn > 1) MultiByteToWideChar(CP_UTF8, 0, initial.c_str(), -1, winit.data(), wn);
  PromptCtx ctx{title, prompt, save_lbl, clear_lbl, winit, max_len};
  alignas(4) uint8_t buf[2048] = {}; uint8_t* p = buf;
  auto align4 = [&] { while (((uintptr_t)p & 3) != 0) *p++ = 0; };
  auto w16 = [&](uint16_t v) { *(uint16_t*)p = v; p += 2; };
  auto w32 = [&](uint32_t v) { *(uint32_t*)p = v; p += 4; };
  auto wstr = [&](const wchar_t* s) { while (*s) w16((uint16_t)*s++); w16(0); };
  auto* dt = (DLGTEMPLATE*)p;
  dt->style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT;
  dt->dwExtendedStyle = 0; dt->cdit = 5; dt->x = 0; dt->y = 0; dt->cx = 230; dt->cy = 96; p += sizeof(DLGTEMPLATE);
  w16(0); w16(0); wstr(L""); w16(9); wstr(L"Segoe UI");
  auto add_item = [&](uint32_t style, int16_t x, int16_t y, int16_t cx, int16_t cy, uint16_t id, uint16_t cls, const wchar_t* txt) {
    align4(); w32(style); w32(0); w16((uint16_t)x); w16((uint16_t)y); w16((uint16_t)cx); w16((uint16_t)cy); w16(id);
    w16(0xFFFF); w16(cls); wstr(txt); w16(0);
  };
  add_item(WS_CHILD | WS_VISIBLE | SS_LEFT, 12, 10, 206, 22, 103, 0x0082, L"");
  add_item(WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 12, 36, 206, 15, 101, 0x0081, L"");
  add_item(WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 12, 64, 64, 18, IDOK, 0x0080, L"Save");
  add_item(WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 83, 64, 64, 18, 102, 0x0080, L"Clear");
  add_item(WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 154, 64, 64, 18, IDCANCEL, 0x0080, L"Cancel");
  HWND owner = FindWindowW(L"UnityWndClass", nullptr);
  INT_PTR rc = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), dt, owner, prompt_dlg_proc, (LPARAM)&ctx);
  if (rc == 1) out = rt_utf8(ctx.text.c_str());
  else if (rc == 2) out.clear();
  return (int)rc;
}

SV void clicked_paste(Obj, void*) {
  submit_invite(from_clipboard());
}
SV void clicked_type_invite(Obj, void*) { g_join_typing = true; g_join_dirty = true; }
SV void clicked_server(Obj, void*) {
  std::string out;
  int rc = win_prompt_dialog(L"Dedicated Server",
                             L"Enter server IP or hostname (default port 27890). Click Clear Server for built-in LAN / Online P2P.",
                             mp_get_server(), L"Save", L"Clear Server", 200, out);
  if (rc == 0) return;
  if (!mp_set_server(rc == 2 ? "" : out)) return say("Invalid server", "Use host or host:port, or click Clear Server for built-in P2P.");
  g_join_online = false; g_join_dirty = true; g_server_dirty = true;
  std::string s = mp_get_server();
  say(s.empty() ? "Built-in P2P" : "Server saved", s.empty() ? "Using built-in LAN / Online P2P." : ("Dedicated server set to " + s + ".").c_str());
}
SV void clicked_name(Obj, void*) {
  std::string out;
  int rc = win_prompt_dialog(L"Player Name",
                             L"Enter your multiplayer display name (max 24 chars).",
                             mp_get_player_name(), L"Save", L"Reset", 24, out);
  if (rc == 0) return;
  if (!mp_set_player_name(rc == 2 ? "" : out)) return say("Name not allowed", "Please choose a different player name.");
  g_name_dirty = true;
  std::string n = mp_get_player_name();
  say(n.empty() ? "Name reset" : "Name saved", n.empty() ? "Using default player name." : ("Display name set to " + n + ".").c_str());
}
SV void clicked_join_pill(Obj, void*) { g_join_online = !g_join_online; g_join_typing = false; g_join_dirty = true; }
SV void clicked_pill(Obj, void*) { mp_online(!online(mp_state())); }

void draw_pill(Obj pill, bool is_on) {                       // the original has one drawing for each side
  Obj l = must(pill, "[Image] Toggle Free For All"), r = must(pill, "[Image] Toggle Teams"); if (!l || !r) return; show(go_of(l), !is_on); show(go_of(r), is_on);
  for (Obj side : {l, r}) {
    if (Obj t = deep(side, "[Text - RTLTMP] Free For All")) { place(t, {{0, 0}, {.5f, 1}, {0, 0}, {-24, 0}, kMid}); label(t, "LAN"); }
    if (Obj t = deep(side, "[Text - RTLTMP] Teams")) { place(t, {{.5f, 0}, {1, 1}, {0, 0}, {-24, 0}, kMid}); label(t, "ONLINE"); }
  }
}
void decorate(Obj page) {
  Obj root = tr_of(go_of(page));
  if (alive(g_server_btn.get())) { g_join_dirty = true; g_server_dirty = true; return; }
  Obj mode = must(root, "[Container] Mode Toggle");
  // Join: LAN | ONLINE toggle above Lobby Input, with Online Invite Box + PASTE replacing the 4-letter boxes in ONLINE mode.
  Obj panel = must(root, "[Container] [Perspective] Join/Create game"), lobby_input = panel ? must(panel, "[Container] [4. scriptAnim] Lobby Input") : nullptr;
  Obj jdigits = lobby_input ? must(lobby_input, "[Button] Digits") : nullptr, join = lobby_input ? must(lobby_input, "[Button] Join Lobby") : nullptr;
  Obj info = panel ? must(panel, "[Text - RTLTMP] [5. scriptAnim] Enter Code Info") : nullptr, create = must(root, "[Button] [7. scriptAnim] Create a Game");
  if (panel && mode && lobby_input && jdigits && join && create) {
    V2 li_pos{4, -138}; call(lobby_input, "set_anchoredPosition", {&li_pos});
    if (info) place(info, {{0, 1}, {1, 1}, {0, -334}, {-120, 72}, kMid});
    Obj jp = clone(go_of(mode), panel); strip(go_of(jp)); place(jp, {{.5f, 1}, {.5f, 1}, {0, -252}, {340, 56}, kMid}); V3 one{1, 1, 1}; call(jp, "set_localScale", {&one}); show(go_of(jp), true);
    Obj jpb = button_in(must(jp, "[Button] Mode Toggle")); on_click(jpb, clicked_join_pill); g_join_pill.set(jp); draw_pill(jp, g_join_online);

    Obj ob = clone(go_of(jdigits), lobby_input); strip(go_of(ob)); int zero = 0; call(ob, "SetSiblingIndex", {&zero}); make_single_readout_box(ob, true);
    if (Obj t = readout_text_in(ob)) setup_readout(t, "Click to type invite\nor press PASTE", 18.f, 28.f);
    Obj obb = button_in(ob); on_click(obb, clicked_type_invite); show(go_of(ob), false); g_join_online_box.set(ob);

    Obj b = clone(go_of(join), lobby_input); strip(go_of(b)); if (Obj t = deep(b, "[Text - RTLTMP] Join")) setup_readout(t, "PASTE", 22.f, 40.f);
    Obj hb = button_in(b); on_click(hb, clicked_paste); show(go_of(b), false); g_paste.set(b);

    Obj sb = clone(go_of(join), panel); strip(go_of(sb)); place(sb, {{.5f, 1}, {.5f, 1}, {170, -252}, {200, 60}, kMid}); V3 s_one{1, 1, 1}; call(sb, "set_localScale", {&s_one}); tuck_sparkle(sb);
    if (Obj t = deep(sb, "[Text - RTLTMP] Join")) { place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid}); setup_readout(t, "SERVER", 16.f, 26.f); }
    Obj sbb = button_in(sb); on_click(sbb, clicked_server); show(go_of(sb), true); g_server_btn.set(sb);

    auto find_custom_card = [&](auto&& self, Obj t) -> Obj {
      if (!alive(t)) return nullptr;
      for (int i = 0, n = unbox<int>(call(t, "get_childCount")); i < n; ++i) {
        Obj c = call(t, "GetChild", {&i}); if (!alive(c)) continue;
        std::string lo = name_of(c); for (char& ch : lo) ch = (char)tolower((u8)ch);
        if ((lo.find("custom") != std::string::npos || lo.find("character") != std::string::npos) &&
            lo.find("text") == std::string::npos && lo.find("header") == std::string::npos &&
            lo.find("title") == std::string::npos && lo.find("label") == std::string::npos &&
            lo.find("icon") == std::string::npos && unbox<int>(call(c, "get_childCount")) > 0) return c;
        if (Obj r = self(self, c)) return r;
      }
      return nullptr;
    };
    Obj name_parent = root; Rt name_rt{{.5f, .5f}, {.5f, .5f}, {360, -250}, {260, 56}, kMid};
    if (Obj cc = find_custom_card(find_custom_card, root)) {
      name_parent = cc; name_rt = {{.5f, 0}, {.5f, 0}, {0, 32}, {260, 56}, kMid};
    }
    Obj nb = clone(go_of(join), name_parent); strip(go_of(nb)); place(nb, name_rt); call(nb, "set_localScale", {&s_one}); tuck_sparkle(nb);
    if (Obj t = deep(nb, "[Text - RTLTMP] Join")) { place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid}); std::string cn = mp_get_player_name(); setup_readout(t, cn.empty() ? "SET NAME" : ("NAME: " + cn), 14.f, 24.f); }
    Obj nbb = button_in(nb); on_click(nbb, clicked_name); show(go_of(nb), true); g_name_btn.set(nb);

    link(jpb, Down, button_in(join)); link(jpb, RightOf, sbb); link(sbb, LeftOf, jpb); link(sbb, RightOf, nbb); link(nbb, LeftOf, sbb); link(sbb, Up, button_in(join)); link(sbb, Down, button_in(create));
    link(obb, RightOf, hb); link(hb, LeftOf, obb); link(hb, Up, jpb); link(hb, Down, button_in(create));
    link(button_in(join), Up, jpb); link(button_in(create), Up, button_in(join));
    g_join_digits.set(jdigits); g_join_btn.set(join); if (info) g_join_info.set(info); g_join_dirty = true; g_server_dirty = true; g_name_dirty = true;
  }
  // Host: LAN | ONLINE switch beside Share Game, Share button restored, and Online Invite readout replacing the 4-letter boxes when ONLINE.
  Obj area = must(root, "[Container] [AB] Lobby Code"), share = must(root, "[Button] Share Code"), digits = area ? must(area, "[Container] Digits") : nullptr, cpu = must(root, "[Button] CPU Toggle"), left = must(root, "[Button] Left Map Pack"), right = must(root, "[Button] Right Map Pack"), header = area ? deep(area, "[Text - RTLTMP] Share Game") : nullptr;
  if (area && mode && share && digits && cpu) {
    if (Obj hhdr_box = deep(area, "[Container] [3. scriptAnim] Header Lobby Code")) { V2 hsz{300, 56}, hpos{56, -58}; call(hhdr_box, "set_sizeDelta", {&hsz}); call(hhdr_box, "set_anchoredPosition", {&hpos}); }
    Obj p = clone(go_of(mode), area); strip(go_of(p)); place(p, {{0, 1}, {0, 1}, {510, -96}, {280, 52}, kMid}); show(go_of(p), true); Obj hb = button_in(must(p, "[Button] Mode Toggle")); on_click(hb, clicked_pill); g_pill.set(p); draw_pill(p, online(g_shown));
    Obj hob = clone(go_of(digits), call(digits, "get_parent")); strip(go_of(hob)); int zero = 0; call(hob, "SetSiblingIndex", {&zero}); V2 d{321, -84}; call(hob, "set_anchoredPosition", {&d}); make_single_readout_box(hob, false); show(go_of(hob), false); g_host_online_box.set(hob);
    strip(go_of(share)); g_share.set(share); strip(go_of(digits)); call(digits, "set_anchoredPosition", {&d}); g_host_digits.set(digits); if (header) g_host_header.set(header);
    Obj sb = button_in(share), cb = button_in(cpu);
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
  std::string text = managed(*(Obj*)(sheet + 0x18)), c = code(), srv = mp_get_server();
  if (!srv.empty()) {
    std::string msg = "Join my ChuChu Rocket! Universe game on " + srv + "! Room code: " + c;
    if (!to_clipboard(msg)) return say("Could not copy", "Another program is using the clipboard. Try again.");
    return say("Room code copied", ("Share code " + c + " for server " + srv + ".").c_str());
  }
  std::string invite = mp_invite(c); size_t i = c.empty() ? std::string::npos : text.rfind(c); if (!invite.empty() && i != std::string::npos) text.replace(i, c.size(), invite);
  if (!to_clipboard(text)) return say("Could not copy", "Another program is using the clipboard. Try again.");
  say("Invite copied", invite.empty() ? "Friends on this network can also type the four letters." : mp_state() == MpOnline::Manual ? "First forward TCP port 27891 to this PC on your router." : "Send it to a friend. They press Paste to join.");
}

void mp_ui_tick() {
  if (mp_take_host_left()) say("Host left", "The host closed the lobby.");
  Obj page = g_lobby.get(); if (!page) return; if (g_decorate) { g_decorate = false; decorate(page); }
  bool in_lobby = flag(page, kInLobby), host = flag(page, kIsHost);
  std::string srv = mp_get_server(); bool has_srv = !srv.empty();
  if (srv != g_server_shown) { g_server_shown = srv; g_server_dirty = true; g_join_dirty = true; }
  MpOnline s = mp_state(); bool on = !has_srv && online(s);

  // Guest Join panel
  if (Obj jp = g_join_pill.get()) show(go_of(jp), !in_lobby && !has_srv);
  if (Obj sb = g_server_btn.get()) show(go_of(sb), !in_lobby);
  if (Obj nb = g_name_btn.get()) show(go_of(nb), !in_lobby);
  std::string cur_name = mp_get_player_name();
  if (cur_name != g_name_shown) { g_name_shown = cur_name; g_name_dirty = true; }
  if (g_name_dirty) {
    g_name_dirty = false;
    if (Obj nb = g_name_btn.get()) if (Obj t = deep(nb, "[Text - RTLTMP] Join")) {
      place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid});
      setup_readout(t, cur_name.empty() ? "SET NAME" : ("NAME: " + cur_name), 14.f, 24.f);
    }
  }
  if (!in_lobby) {
    bool show_box = !has_srv && g_join_online;
    if (Obj jd = g_join_digits.get()) show(go_of(jd), !show_box);
    if (Obj jb = g_join_btn.get()) show(go_of(jb), !show_box);
    if (Obj ob = g_join_online_box.get()) show(go_of(ob), show_box);
    if (Obj pb = g_paste.get()) show(go_of(pb), show_box);
    if (!has_srv && g_join_online && g_join_typing) {
      std::string typed = managed(scall("UnityEngine", "Input", "get_inputString"));
      for (char ch : typed) {
        if (ch == '\b') { if (!g_guest_typed.empty()) g_guest_typed.pop_back(); g_join_dirty = true; }
        else if (ch == '\n' || ch == '\r') { submit_invite(g_guest_typed); break; }
        else if ((isalnum((u8)ch) || ch == '-') && g_guest_typed.size() < 36) { g_guest_typed += (char)toupper((u8)ch); g_join_dirty = true; }
      }
    }
    if (g_server_dirty) {
      g_server_dirty = false;
      if (Obj jp = g_join_pill.get()) place(jp, {{.5f, 1}, {.5f, 1}, {-110, -252}, {320, 56}, kMid});
      if (Obj sb = g_server_btn.get()) {
        place(sb, has_srv ? Rt{{.5f, 1}, {.5f, 1}, {0, -252}, {520, 60}, kMid} : Rt{{.5f, 1}, {.5f, 1}, {170, -252}, {200, 60}, kMid});
        if (Obj t = deep(sb, "[Text - RTLTMP] Join")) { place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid}); setup_readout(t, has_srv ? ("SERVER: " + srv) : "SERVER", 14.f, 26.f); }
      }
    }
    if (g_join_dirty) {
      g_join_dirty = false;
      if (!has_srv) if (Obj jp = g_join_pill.get()) draw_pill(jp, g_join_online);
      std::string box_txt = g_join_typing ? (format_invite_two_lines(g_guest_typed) + "_")
                          : (g_guest_invite_shown.empty() ? "Click to type invite\nor press PASTE" : g_guest_invite_shown);
      if (Obj ob = g_join_online_box.get()) if (Obj t = readout_text_in(ob)) setup_readout(t, box_txt, 16.f, 28.f);
      if (Obj ji = g_join_info.get()) {
        std::string info_txt = has_srv ? ("Dedicated server: " + srv + " — enter a 4-letter code, Create a Game, or Quick Match.")
                             : g_join_online ? "Click the box to type an Online Invite, or press PASTE."
                             : "Same network? Enter a 4-letter code (Quick Match is LAN-only without a Server).";
        setup_readout(ji, info_txt, 14.f, 22.f);
      }
    }
  } else {
    if (Obj ob = g_join_online_box.get()) show(go_of(ob), false);
    if (Obj pb = g_paste.get()) show(go_of(pb), false);
  }

  // Host panel
  if (Obj p = g_pill.get()) show(go_of(p), host && !has_srv);
  if (Obj sh = g_share.get()) show(go_of(sh), host);
  if (host) {
    if (Obj hd = g_host_digits.get()) show(go_of(hd), !on);
    if (Obj hob = g_host_online_box.get()) show(go_of(hob), on);
    std::string body, hdr = has_srv ? "Server Room Code" : (on ? "Online Invite" : "LAN Room Code");
    if (on) {
      std::string inv = mp_invite(code());
      if (s == MpOnline::Opening) body = "Going online...\nAsking router to open port";
      else if (s == MpOnline::Ready && !inv.empty()) body = format_invite_two_lines(inv);
      else if (s == MpOnline::Manual && !inv.empty()) { body = format_invite_two_lines(inv); hdr = "Forward TCP 27891"; }
      else body = "Preparing invite...";
    }
    if (Obj hh = g_host_header.get()) { show(go_of(hh), true); label(hh, hdr); }
    if (on && body != g_host_text_shown) { g_host_text_shown = body; if (Obj hob = g_host_online_box.get()) if (Obj t = readout_text_in(hob)) setup_readout(t, body, 16.f, 28.f); }
  } else {
    if (Obj hob = g_host_online_box.get()) show(go_of(hob), false);
    if (Obj hd = g_host_digits.get()) show(go_of(hd), false);
    if (Obj hh = g_host_header.get()) show(go_of(hh), false);
    g_host_text_shown.clear();
  }

  if (s == g_shown) return; g_shown = s; if (Obj p = g_pill.get()) draw_pill(p, on);
  switch (s) {
    case MpOnline::Opening: say("Going online", "Asking your router to let your friends in..."); break;
    case MpOnline::Ready: say("You are online", "Press Share to copy an invite for your friends."); break;
    case MpOnline::Manual: say("One more step", "Forward TCP port 27891 to this PC on your router, then press Share."); break;
    case MpOnline::Blocked: say("Friends can't reach you", "Your provider shares one address between homes. Let a friend host."); break;
    case MpOnline::Failed: say("Could not go online", "Check your internet connection and try again."); break;
    default: break;
  }
}
