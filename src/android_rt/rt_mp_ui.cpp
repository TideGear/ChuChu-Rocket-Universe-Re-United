// In-game LAN / ONLINE multiplayer UI for Android, iPhone/iPad (both iOS 1.3.0) and Mac (1.2.1). Windows has multiplayer_ui.cpp.
// Clones existing GameLobby buttons/boxes so LAN uses the original 4-letter code
// and ONLINE shows the real 32-char invite (host) or a dedicated Invite + PASTE box (guest).
#include "rt_android.h"
#include "../multiplayer.h"

#include <stdint.h>
#include <string.h>

#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

#if defined(__APPLE__) && defined(__x86_64__)
#define CCR_TAP "Click"
#define CCR_TAP_LOWER "click"
#else
#define CCR_TAP "Tap"
#define CCR_TAP_LOWER "tap"
#endif

namespace {

using Obj = uint8_t*;
struct V2 { float x, y; };
struct V3 { float x, y, z; };
struct Rt { V2 min, max, pos, size, pivot; };
constexpr V2 kMid{0.5f, 0.5f};

constexpr uint32_t kInLobby = 0x80;     // GameLobby.InLobby (Bindable<bool>)
constexpr uint32_t kIsHost = 0xA0;      // GameLobby.IsHost (Bindable<bool>)
constexpr uint32_t kInput = 0xD8;       // GameLobby.m_lobbyCodeInput (TMP_InputField)

template <class F>
F api(const char* name) {
  return reinterpret_cast<F>(rt_img_export(name));
}

bool alive(Obj o) {
  return o && *reinterpret_cast<void**>(o + 0x10) != nullptr;
}

void* class_of(Obj o) {
  return *reinterpret_cast<void**>(o);
}

void* find_class(const char* ns, const char* name) {
  static auto get_domain = api<void* (*)()>("_il2cpp_domain_get");
  static auto get_asms = api<void** (*)(void*, size_t*)>("_il2cpp_domain_get_assemblies");
  static auto get_img = api<void* (*)(void*)>("_il2cpp_assembly_get_image");
  static auto from_name = api<void* (*)(void*, const char*, const char*)>("_il2cpp_class_from_name");
  if (!get_domain || !get_asms || !get_img || !from_name) return nullptr;
  size_t count = 0;
  void** asms = get_asms(get_domain(), &count);
  for (size_t i = 0; i < count; ++i) {
    void* img = get_img(asms[i]);
    if (!img) continue;
    if (void* cls = from_name(img, ns, name)) return cls;
  }
  return nullptr;
}

Obj type_of(const char* ns, const char* name) {
  static std::map<std::string, void*> cache;
  std::string key = std::string(ns) + "::" + name;
  void*& c = cache[key];
  if (!c) c = find_class(ns, name);
  if (!c) return nullptr;
  static auto cls_type = api<void* (*)(void*)>("_il2cpp_class_get_type");
  static auto type_obj = api<Obj (*)(void*)>("_il2cpp_type_get_object");
  return (cls_type && type_obj) ? type_obj(cls_type(c)) : nullptr;
}

void* find_method(void* cls, const char* name, uint32_t args) {
  static auto find = api<void* (*)(void*, const char*, int)>("_il2cpp_class_get_method_from_name");
  const char* sig = strchr(name, '(');
  if (!sig) return find ? find(cls, name, static_cast<int>(args)) : nullptr;
  static auto next = api<void* (*)(void*, void**)>("_il2cpp_class_get_methods");
  static auto up = api<void* (*)(void*)>("_il2cpp_class_get_parent");
  static auto mname = api<const char* (*)(void*)>("_il2cpp_method_get_name");
  static auto count = api<uint32_t (*)(void*)>("_il2cpp_method_get_param_count");
  static auto param = api<void* (*)(void*, uint32_t)>("_il2cpp_method_get_param");
  static auto tname = api<char* (*)(void*)>("_il2cpp_type_get_name");
  static auto release = api<void (*)(void*)>("_il2cpp_free");
  if (!next || !up || !mname || !count || !param || !tname || !release) return nullptr;
  std::string want(name, sig);
  for (; cls; cls = up(cls)) {
    for (void *it = nullptr, *m = nullptr; (m = next(cls, &it));) {
      if (want != mname(m) || count(m) != args) continue;
      std::string have = "(";
      for (uint32_t i = 0; i < args; ++i) {
        char* t = tname(param(m, i));
        if (i) have += ',';
        have += t ? t : "";
        if (t) release(t);
      }
      if (have + ')' == sig) return m;
    }
  }
  return nullptr;
}

Obj invoke(void* cls, Obj self, const char* name, std::initializer_list<const void*> args) {
  if (!cls) return nullptr;
  static std::map<std::pair<void*, std::string>, void*> cache;
  static auto run = api<Obj (*)(void*, void*, void**, void**)>("_il2cpp_runtime_invoke");
  if (!run) return nullptr;
  auto [it, fresh] = cache.try_emplace({cls, std::string(name) + '/' + std::to_string(args.size())}, nullptr);
  if (fresh) {
    it->second = find_method(cls, name, static_cast<uint32_t>(args.size()));
    if (!it->second) rt_log("mp_ui: missing method %s/%zu", name, args.size());
  }
  if (!it->second) return nullptr;
  void* a[12] = {};
  size_t n = 0;
  for (const void* p : args) a[n++] = const_cast<void*>(p);
  void* ex = nullptr;
  Obj r = run(it->second, self, a, &ex);
  if (ex) {
    static std::string last;
    char msg[512] = {};
    if (auto fmt = api<void (*)(void*, char*, int)>("_il2cpp_format_exception")) fmt(ex, msg, sizeof(msg));
    std::string m = std::string(name) + ": " + msg;
    if (m != last) {
      last = m;
      rt_log("mp_ui: EXC %s", m.c_str());
    }
    return nullptr;
  }
  return r;
}

Obj call(Obj self, const char* name, std::initializer_list<const void*> args = {}) {
  return self ? invoke(class_of(self), self, name, args) : nullptr;
}

Obj scall(const char* ns, const char* cls, const char* name, std::initializer_list<const void*> args = {}) {
  static std::map<std::string, void*> cache;
  std::string key = std::string(ns) + "::" + cls;
  void*& c = cache[key];
  if (!c) c = find_class(ns, cls);
  return c ? invoke(c, nullptr, name, args) : nullptr;
}

template <class T>
T unbox(Obj o, T def = {}) {
  return o ? *reinterpret_cast<T*>(o + 0x10) : def;
}

Obj mstr(const std::string& s) {
  return static_cast<Obj>(rt_il2cpp_string_new(s.c_str()));
}

std::string managed(Obj s) {
  if (!s) return "";
  char buf[4096];
  rt_il2cpp_string_to_utf8(s, buf, sizeof(buf));
  return buf;
}

struct Held {
  uint32_t h = 0;
  void set(Obj o) {
    static auto mk = api<uint32_t (*)(void*, int)>("_il2cpp_gchandle_new");
    static auto rm = api<void (*)(uint32_t)>("_il2cpp_gchandle_free");
    if (h && rm) rm(h);
    h = (o && mk) ? mk(o, 0) : 0;
  }
  Obj get() const {
    static auto f = api<Obj (*)(uint32_t)>("_il2cpp_gchandle_get_target");
    Obj o = (h && f) ? f(h) : nullptr;
    return alive(o) ? o : nullptr;
  }
  void clear() { set(nullptr); }
};

std::string name_of(Obj o) {
  Obj s = alive(o) ? call(o, "get_name") : nullptr;
  return managed(s);
}

Obj go_of(Obj c) { return call(c, "get_gameObject"); }
Obj tr_of(Obj go) { return call(go, "get_transform"); }
void show(Obj go, bool on) {
  if (!alive(go)) return;
  if (static_cast<bool>(unbox<uint8_t>(call(go, "get_activeSelf"))) == on) return;
  uint8_t b = on ? 1 : 0;
  call(go, "SetActive", {&b});
}
void destroy_imm(Obj o) {
  if (alive(o)) scall("UnityEngine", "Object", "DestroyImmediate(UnityEngine.Object)", {o});
}
void place(Obj t, const Rt& r) {
  if (!alive(t)) return;
  call(t, "set_anchorMin", {&r.min});
  call(t, "set_anchorMax", {&r.max});
  call(t, "set_pivot", {&r.pivot});
  call(t, "set_sizeDelta", {&r.size});
  call(t, "set_anchoredPosition", {&r.pos});
}
Obj component(Obj o, const char* ns, const char* cls) {
  Obj t = type_of(ns, cls);
  Obj c = t ? call(o, "GetComponent(System.Type)", {t}) : nullptr;
  return alive(c) ? c : nullptr;
}
Obj clone(Obj go, Obj parent_tr) {
  uint8_t world = 0;
  Obj c = scall("UnityEngine", "Object",
                "Instantiate(UnityEngine.Object,UnityEngine.Transform,System.Boolean)",
                {go, parent_tr, &world});
  return alive(c) ? tr_of(c) : nullptr;
}
Obj deep(Obj t, const char* name) {
  if (!alive(t)) return nullptr;
  int n = unbox<int>(call(t, "get_childCount"));
  for (int i = 0; i < n; ++i) {
    Obj c = call(t, "GetChild", {&i});
    if (!alive(c)) continue;
    if (name_of(c) == name) return c;
    if (Obj r = deep(c, name)) return r;
  }
  return nullptr;
}
Obj must(Obj t, const char* name) {
  Obj r = deep(t, name);
  if (!r) rt_log("mp_ui: \"%s\" not found", name);
  return r;
}
Obj button_in(Obj t) { return t ? component(go_of(t), "Hardlight.UI", "HLButton") : nullptr; }

// Remove animation/platform scripts from cloned objects while keeping visual + button components.
void strip(Obj go) {
  static auto cname = api<const char* (*)(void*)>("_il2cpp_class_get_name");
  uint8_t no = 0, yes = 1;
  Obj a = call(go, "GetComponentsInternal",
               {type_of("UnityEngine", "MonoBehaviour"), &no, &no, &yes, &no, nullptr});
  uint64_t n = a ? *reinterpret_cast<uint64_t*>(a + 0x18) : 0;
  for (uint64_t i = 0; i < n; ++i) {
    Obj c = reinterpret_cast<Obj*>(a + 0x20)[i];
    if (!alive(c)) continue;
    std::string_view k = cname ? cname(class_of(c)) : "";
    if (k != "HLButton" && k != "Image" && k != "Touchable" && k != "AudioTrigger" &&
        k != "RTLTextMeshPro" && k != "TextMeshProUGUI" && k != "TMP_SubMeshUI") {
      destroy_imm(c);
    }
  }
}

void set_label(Obj text_tr, const std::string& s) {
  if (!alive(text_tr)) return;
  Obj go = go_of(text_tr);
  if (Obj l = component(go, "Hardlight.Localisation", "LocalisedUIString")) {
    uint8_t off = 0;
    call(l, "set_enabled", {&off});
  }
  if (Obj t = component(go, "RTLTMPro", "RTLTextMeshPro")) {
    call(t, "set_text", {mstr(s)});
  }
}

void setup_readout(Obj text_tr, const std::string& s, float min_sz = 16.0f, float max_sz = 34.0f) {
  if (!alive(text_tr)) return;
  Obj go = go_of(text_tr);
  if (Obj l = component(go, "Hardlight.Localisation", "LocalisedUIString")) {
    uint8_t off = 0;
    call(l, "set_enabled", {&off});
  }
  Obj t = component(go, "RTLTMPro", "RTLTextMeshPro");
  if (!t) return;
  uint8_t on = 1;
  int center = 514;
  call(t, "set_enableAutoSizing", {&on});
  call(t, "set_fontSizeMin", {&min_sz});
  call(t, "set_fontSizeMax", {&max_sz});
  call(t, "set_enableWordWrapping", {&on});
  call(t, "set_alignment", {&center});
  call(t, "set_text", {mstr(s)});
}

std::string format_invite_two_lines(const std::string& inv) {
  if (inv.size() == 32 && inv[18] == '-') {
    std::string out = inv;
    out[18] = '\n';
    return out;
  }
  return inv;
}

void draw_pill(Obj pill, bool online) {
  if (!alive(pill)) return;
  Obj l = must(pill, "[Image] Toggle Free For All");
  Obj r = must(pill, "[Image] Toggle Teams");
  if (!l || !r) return;
  show(go_of(l), !online);
  show(go_of(r), online);
  for (Obj side : {l, r}) {
    if (Obj t = deep(side, "[Text - RTLTMP] Free For All")) {
      place(t, {{0, 0}, {0.5f, 1}, {0, 0}, {-16, 0}, kMid});
      setup_readout(t, "LAN", 18.0f, 30.0f);
    }
    if (Obj t = deep(side, "[Text - RTLTMP] Teams")) {
      place(t, {{0.5f, 0}, {1, 1}, {side == l ? -5.0f : 0.0f, 0}, {-34, 0}, kMid});  // ONLINE is narrower than LAN's half so its last letter clears the round end, and sits left of the middle when no knob is around it
      setup_readout(t, "ONLINE", 16.0f, 30.0f);
    }
  }
}

void make_single_readout_box(Obj box, bool is_button) {
  if (!alive(box)) return;
  Obj container = is_button ? deep(box, "Scale Root: Digits") : box;
  if (!alive(container)) container = box;
  Obj d1 = nullptr;
  // Remove Digits 2..4, Digit Dot dividers, and InvisibleInput; find Digit 1 (matches "[Container] Digit 1" and "[Text - RTLTMP] Digit 1").
  for (int i = unbox<int>(call(container, "get_childCount")) - 1; i >= 0; --i) {
    Obj c = call(container, "GetChild", {&i});
    if (!alive(c)) continue;
    std::string n = name_of(c);
    if (n.find("Digit 2") != std::string::npos ||
        n.find("Digit 3") != std::string::npos ||
        n.find("Digit 4") != std::string::npos ||
        n.find("Digit Dot") != std::string::npos ||
        n.find("InvisibleInput") != std::string::npos) {
      destroy_imm(go_of(c));
    } else if (!d1 && n.find("Digit 1") != std::string::npos) {
      d1 = c;
    }
  }
  if (d1) {
    place(d1, {{0, 0}, {1, 1}, {0, 0}, {-28, -14}, kMid});
    // In Guest panel "[Container] Digit 1" holds a child "[Text - RTLTMP] Digit 1".
    if (Obj inner = deep(d1, "[Text - RTLTMP] Digit 1")) {
      place(inner, {{0, 0}, {1, 1}, {0, 0}, {0, 0}, kMid});
    }
  }
}

Obj readout_text_in(Obj box) {
  if (!alive(box)) return nullptr;
  Obj t = deep(box, "[Text - RTLTMP] Digit 1");
  if (!t) t = deep(box, "Digit 1");
  return t;
}

bool is_online(MpOnline s) {
  return s == MpOnline::Opening || s == MpOnline::Ready || s == MpOnline::Manual;
}

bool flag(Obj page, uint32_t field) {
  Obj b = page ? *reinterpret_cast<Obj*>(page + field) : nullptr;
  return b && unbox<uint8_t>(call(b, "get_Value")) != 0;
}

Held g_lobby;
Held g_join_pill, g_join_digits, g_join_btn, g_join_online_box, g_paste_btn, g_server_btn, g_name_btn, g_join_info;
Held g_host_pill, g_host_digits, g_host_online_box, g_host_share, g_host_header;
bool g_join_online = false;
bool g_join_dirty = true;
std::string g_guest_invite_shown;
std::string g_guest_invite_raw;
std::mutex g_pending_mtx;
std::string g_pending_invite;
bool g_has_pending_invite = false;
std::string g_pending_server;
bool g_has_pending_server = false;
std::string g_pending_name;
bool g_has_pending_name = false;
std::string g_server_shown;
std::string g_name_shown;
bool g_server_dirty = true;
bool g_name_dirty = true;
MpOnline g_host_shown = MpOnline::Off;
std::string g_host_text_shown;
bool g_decorated = false;

std::string read_host_code(Obj page) {
  if (page) {
    Obj inp = *reinterpret_cast<Obj*>(page + kInput);
    if (alive(inp)) {
      std::string s = managed(call(inp, "get_text"));
      if (s.size() == 4) return s;
    }
  }
  if (Obj hd = g_host_digits.get()) {
    std::string out;
    for (const char* nm : {"[Text - RTLTMP] Digit 1", "[Text - RTLTMP] Digit 2",
                           "[Text - RTLTMP] Digit 3", "[Text - RTLTMP] Digit 4"}) {
      if (Obj dt = deep(hd, nm)) {
        if (Obj tm = component(go_of(dt), "RTLTMPro", "RTLTextMeshPro")) {
          out += managed(call(tm, "get_text"));
        }
      }
    }
    if (out.size() == 4) return out;
  }
  return "";
}

void on_click(Obj button, void (*fn)(Obj, void*)) {
  if (!alive(button)) return;
  static auto mk = api<Obj (*)(void*)>("_il2cpp_object_new");
  static void* action = find_class("UnityEngine.Events", "UnityAction");
  Obj page = g_lobby.get();
  if (!mk || !action || !page) return;
  void* m = find_method(class_of(page), "Action_ShareLobby", 0);
  Obj cur_ev = call(button, "get_OnClick");
  void* ev = cur_ev ? class_of(cur_ev) : nullptr;
  if (!m || !ev) return;
  Obj e = mk(ev);
  Obj a = mk(action);
  invoke(ev, e, ".ctor", {});
  invoke(action, a, ".ctor", {page, &m});
  *reinterpret_cast<void**>(a + 0x10) = reinterpret_cast<void*>(fn);
  call(e, "AddListener", {a});
  call(button, "set_OnClick", {e});
  uint8_t yes = 1;
  call(button, "set_Interactable", {&yes});
}

void clicked_join_pill(Obj, void*) {
  g_join_online = !g_join_online;
  g_join_dirty = true;
  rt_log("mp_ui: join_pill -> %s", g_join_online ? "ONLINE" : "LAN");
}

void clicked_host_pill(Obj, void*) {
  bool next = !is_online(mp_state());
  rt_log("mp_ui: host_pill -> %s", next ? "ONLINE" : "LAN");
  mp_online(next);
}

void apply_invite_text(const std::string& raw, bool show_toast_on_err) {
  Obj page = g_lobby.get();
  if (!page) return;
  std::string c = mp_accept(raw);
  rt_log("mp_ui: submit invite %s", c.empty() ? "invalid" : ("accepted " + c).c_str());
  if (c.empty()) {
    g_guest_invite_shown = "Invalid invite\nTap to retry or PASTE";
    g_join_dirty = true;
    if (show_toast_on_err) rt_host_toast("Could not read Online Invite. Check it and try again.");
    return;
  }
  std::string shown = raw;
  while (!shown.empty() && (shown.back() == '\r' || shown.back() == '\n' || shown.back() == ' ')) shown.pop_back();
  for (size_t i = 0; i + 32 <= shown.size(); ++i) {
    if (shown[i + 4] == '-' && shown[i + 11] == '-' && shown[i + 18] == '-' && shown[i + 25] == '-') {
      shown = shown.substr(i, 32);
      break;
    }
  }
  g_guest_invite_raw = (shown.size() == 32) ? shown : c;
  g_guest_invite_shown = format_invite_two_lines(g_guest_invite_raw);
  g_join_dirty = true;
  if (Obj inp = *reinterpret_cast<Obj*>(page + kInput); alive(inp)) {
    call(inp, "set_text", {mstr(c)});
  }
  call(page, "Action_EnterLobby");
}

void clicked_type_invite(Obj, void*) {
  rt_host_prompt_invite(g_guest_invite_raw.c_str());
}

void tuck_sparkle(Obj btn_tr) {
  if (!alive(btn_tr)) return;
  for (int i = 0, n = unbox<int>(call(btn_tr, "get_childCount")); i < n; ++i) {
    Obj c = call(btn_tr, "GetChild", {&i});
    if (!alive(c)) continue;
    std::string nm = name_of(c);
    if (nm.find("Star") != std::string::npos) {
      V2 anc{0, 1}, piv{0.5f, 0.5f}, pos{18, -10};
      call(c, "set_anchorMin", {&anc});
      call(c, "set_anchorMax", {&anc});
      call(c, "set_pivot", {&piv});
      call(c, "set_anchoredPosition", {&pos});
      V3 sc{0.68f, 0.68f, 1.0f};
      call(c, "set_localScale", {&sc});
    } else {
      tuck_sparkle(c);
    }
  }
}

void clicked_server(Obj, void*) {
  rt_host_prompt_server(mp_get_server().c_str());
}

void clicked_name(Obj, void*) {
  rt_host_prompt_name(mp_get_player_name().c_str());
}

void clicked_paste(Obj, void*) {
  char buf[2048] = {};
  rt_host_clipboard_get(buf, sizeof(buf));
  apply_invite_text(buf, true);
}

void clicked_share(Obj, void*) {
  Obj page = g_lobby.get();
  std::string c = read_host_code(page);
  if (c.empty()) {
    rt_host_toast("Room code not ready yet.");
    return;
  }
  std::string srv = mp_get_server();
  if (!srv.empty()) {
    std::string msg = "Join my ChuChu Rocket! Universe game on " + srv + "! Room code: " + c;
    std::string toast = "Room code copied: " + c;
    rt_host_share_text(msg.c_str(), toast.c_str());
    return;
  }
  MpOnline s = mp_state();
  std::string inv = mp_invite(c);
  if (is_online(s) && !inv.empty()) {
    std::string msg = "Join my ChuChu Rocket! Universe game!\nOnline Invite: " + inv;
    std::string toast = (s == MpOnline::Manual)
                            ? "Invite copied (forward TCP 27891 first)"
                            : "Online Invite copied!";
    rt_host_share_text(msg.c_str(), toast.c_str());
  } else {
    std::string msg = "Join my ChuChu Rocket! Universe LAN game! Room code: " + c;
    std::string toast = "LAN code copied: " + c;
    rt_host_share_text(msg.c_str(), toast.c_str());
  }
}

void decorate(Obj page) {
  Obj root = tr_of(go_of(page));
  if (!alive(root)) return;

  Obj mode = must(root, "[Container] Mode Toggle");

  // --- Guest Join / Create Panel ---
  Obj panel = must(root, "[Container] [Perspective] Join/Create game");
  Obj lobby_input = panel ? must(panel, "[Container] [4. scriptAnim] Lobby Input") : nullptr;
  Obj jdigits = lobby_input ? must(lobby_input, "[Button] Digits") : nullptr;
  Obj jbtn = lobby_input ? must(lobby_input, "[Button] Join Lobby") : nullptr;
  Obj jinfo = panel ? must(panel, "[Text - RTLTMP] [5. scriptAnim] Enter Code Info") : nullptr;

  if (panel && mode && lobby_input && jdigits && jbtn) {
    // Clean, spacious vertical layout:
    //   Banner ("Play With Friends") -> Lobby Input -> LAN | ONLINE pill -> Info text -> OR -> Create a Game
    V2 li_pos{4, -138};
    call(lobby_input, "set_anchoredPosition", {&li_pos});
    if (jinfo) {
      place(jinfo, {{0, 1}, {1, 1}, {0, -334}, {-120, 72}, kMid});
    }

    // 1. LAN | ONLINE toggle pill cleanly BELOW Lobby Input.
    Obj jp = clone(go_of(mode), panel);
    if (jp) {
      strip(go_of(jp));
      place(jp, {{0.5f, 1}, {0.5f, 1}, {0, -252}, {340, 56}, kMid});
      V3 one{1, 1, 1};
      call(jp, "set_localScale", {&one});
      show(go_of(jp), true);
      if (Obj hb = button_in(must(jp, "[Button] Mode Toggle"))) {
        on_click(hb, clicked_join_pill);
      }
      g_join_pill.set(jp);
      draw_pill(jp, g_join_online);
    }

    // 2. Clone [Button] Digits into Online Invite Box (tap to type manually!).
    Obj ob = clone(go_of(jdigits), lobby_input);
    if (ob) {
      strip(go_of(ob));
      int zero = 0;
      call(ob, "SetSiblingIndex", {&zero});
      make_single_readout_box(ob, true);
      if (Obj t = readout_text_in(ob)) {
        setup_readout(t, CCR_TAP " to type invite\nor press PASTE", 18.0f, 30.0f);
      }
      if (Obj hb = button_in(ob)) on_click(hb, clicked_type_invite);
      show(go_of(ob), false);
      g_join_online_box.set(ob);
    }

    // 3. Clone [Button] Join Lobby into PASTE button (exact same slot).
    Obj pb = clone(go_of(jbtn), lobby_input);
    if (pb) {
      strip(go_of(pb));
      if (Obj t = deep(pb, "[Text - RTLTMP] Join")) {
        setup_readout(t, "PASTE", 22.0f, 40.0f);
      }
      if (Obj hb = button_in(pb)) on_click(hb, clicked_paste);
      show(go_of(pb), false);
      g_paste_btn.set(pb);
    }

    // 4. Clone [Button] Join Lobby into Dedicated Server button next to LAN | ONLINE pill.
    Obj sb = clone(go_of(jbtn), panel);
    if (sb) {
      strip(go_of(sb));
      place(sb, {{0.5f, 1}, {0.5f, 1}, {170, -252}, {200, 60}, kMid});
      V3 one{1, 1, 1};
      call(sb, "set_localScale", {&one});
      tuck_sparkle(sb);
      if (Obj t = deep(sb, "[Text - RTLTMP] Join")) {
        place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid});
        setup_readout(t, "SERVER", 16.0f, 26.0f);
      }
      if (Obj hb = button_in(sb)) on_click(hb, clicked_server);
      show(go_of(sb), true);
      g_server_btn.set(sb);
    }

    // 5. Clone [Button] Join Lobby into Player Name button under Customize portrait.
    auto find_custom_card = [&](auto&& self, Obj t) -> Obj {
      if (!alive(t)) return nullptr;
      int n = unbox<int>(call(t, "get_childCount"));
      for (int i = 0; i < n; ++i) {
        Obj c = call(t, "GetChild", {&i});
        if (!alive(c)) continue;
        std::string nm = name_of(c);
        std::string lo = nm;
        for (char& ch : lo) ch = (char)tolower((unsigned char)ch);
        if ((lo.find("custom") != std::string::npos || lo.find("character") != std::string::npos) &&
            lo.find("text") == std::string::npos && lo.find("header") == std::string::npos &&
            lo.find("title") == std::string::npos && lo.find("label") == std::string::npos &&
            lo.find("icon") == std::string::npos && unbox<int>(call(c, "get_childCount")) > 0) {
          return c;
        }
        if (Obj r = self(self, c)) return r;
      }
      return nullptr;
    };
    Obj name_parent = root;
    Rt name_rt{{0.5f, 0.5f}, {0.5f, 0.5f}, {360, -250}, {260, 56}, kMid};
    Obj cc = find_custom_card(find_custom_card, root);
    if (cc) {
      rt_log("mp_ui: NAME button parent=%s", name_of(cc).c_str());
      name_parent = cc;
      name_rt = {{0, 1}, {0, 1}, {130, -10}, {230, 52}, kMid};
    } else {
      rt_log("mp_ui: Customize card not found; using root bottom-right");
      for (int i = 0, n = unbox<int>(call(root, "get_childCount")); i < n; ++i) {
        Obj c = call(root, "GetChild", {&i});
        if (alive(c)) rt_log("mp_ui: root child[%d]=%s", i, name_of(c).c_str());
      }
    }
    Obj nb = clone(go_of(jbtn), name_parent);
    if (nb) {
      strip(go_of(nb));
      place(nb, name_rt);
      V3 one{1, 1, 1};
      call(nb, "set_localScale", {&one});
      tuck_sparkle(nb);
      if (Obj t = deep(nb, "[Text - RTLTMP] Join")) {
        place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid});
        std::string cur = mp_get_player_name();
        setup_readout(t, cur.empty() ? "SET NAME" : ("NAME: " + cur), 14.0f, 24.0f);
      }
      if (Obj hb = button_in(nb)) on_click(hb, clicked_name);
      show(go_of(nb), true);
      g_name_btn.set(nb);
    }

    g_join_digits.set(jdigits);
    g_join_btn.set(jbtn);
    if (jinfo) g_join_info.set(jinfo);
    g_join_dirty = true;
    g_server_dirty = true;
    g_name_dirty = true;
  }

  // --- Host Lobby Code Panel ---
  Obj area = must(root, "[Container] [AB] Lobby Code");
  Obj share = area ? must(area, "[Button] Share Code") : nullptr;
  Obj hdigits = area ? must(area, "[Container] Digits") : nullptr;
  Obj hheader = area ? must(area, "[Text - RTLTMP] Share Game") : nullptr;

  if (area && mode && share && hdigits) {
    // Keep header compact on the left and LAN | ONLINE pill compact beside it with zero overlap.
    if (Obj hhdr_box = deep(area, "[Container] [3. scriptAnim] Header Lobby Code")) {
      V2 hsz{300, 56};
      V2 hpos{56, -68};
      call(hhdr_box, "set_sizeDelta", {&hsz});
      call(hhdr_box, "set_anchoredPosition", {&hpos});
      if (hheader) {  // its own text box fills the label and sits left of the middle, against the curve
        V2 tpos = unbox<V2>(call(hheader, "get_anchoredPosition")), tsz = unbox<V2>(call(hheader, "get_sizeDelta"));
        tpos.x += 8; tsz.x -= 14;
        call(hheader, "set_anchoredPosition", {&tpos});
        call(hheader, "set_sizeDelta", {&tsz});
      }
    }
    Obj hp = clone(go_of(mode), area);
    if (hp) {
      strip(go_of(hp));
      place(hp, {{0, 1}, {0, 1}, {510, -96}, {280, 52}, kMid});
      V3 one{1, 1, 1};
      call(hp, "set_localScale", {&one});
      show(go_of(hp), true);
      if (Obj hb = button_in(must(hp, "[Button] Mode Toggle"))) {
        on_click(hb, clicked_host_pill);
      }
      g_host_pill.set(hp);
      draw_pill(hp, is_online(mp_state()));
    }

    strip(go_of(share));
    if (Obj sb = button_in(share)) on_click(sb, clicked_share);
    g_host_share.set(share);

    Obj hparent = call(hdigits, "get_parent");
    Obj hob = clone(go_of(hdigits), hparent ? hparent : area);
    if (hob) {
      strip(go_of(hob));
      // Keep invite box as sibling 0 so HorizontalLayoutGroup keeps Share Code on the RIGHT.
      int zero = 0;
      call(hob, "SetSiblingIndex", {&zero});
      V2 dpos{321, -84};
      call(hob, "set_anchoredPosition", {&dpos});
      make_single_readout_box(hob, false);
      if (Obj t = readout_text_in(hob)) {
        setup_readout(t, "Going online...", 16.0f, 30.0f);
      }
      show(go_of(hob), false);
      g_host_online_box.set(hob);
    }

    strip(go_of(hdigits));
    V2 dpos{321, -84};
    call(hdigits, "set_anchoredPosition", {&dpos});
    g_host_digits.set(hdigits);
    if (hheader) g_host_header.set(hheader);
  }

  g_decorated = true;
  rt_log("mp_ui: decorated GameLobby successfully");
}

Obj find_active_game_lobby() {
  Obj t = type_of("Game.UI", "GameLobby");
  if (!t) return nullptr;
  Obj arr = scall("UnityEngine", "Resources", "FindObjectsOfTypeAll", {t});
  uint64_t n = arr ? *reinterpret_cast<uint64_t*>(arr + 0x18) : 0;
  for (uint64_t i = 0; i < n; ++i) {
    Obj o = reinterpret_cast<Obj*>(arr + 0x20)[i];
    if (!alive(o)) continue;
    Obj go = go_of(o);
    if (alive(go) && unbox<uint8_t>(call(go, "get_activeInHierarchy")) != 0) {
      return o;
    }
  }
  return nullptr;
}

void update_host_ui(Obj page, bool host) {
  std::string srv = mp_get_server();
  bool has_srv = !srv.empty();
  MpOnline s = mp_state();
  bool on = !has_srv && is_online(s);
  if (Obj hp = g_host_pill.get()) show(go_of(hp), host && !has_srv);
  if (Obj hs = g_host_share.get()) show(go_of(hs), host);
  if (!host) {
    if (Obj hob = g_host_online_box.get()) show(go_of(hob), false);
    if (Obj hd = g_host_digits.get()) show(go_of(hd), false);
    if (Obj hh = g_host_header.get()) show(go_of(hh), false);
    g_host_shown = s;
    g_host_text_shown.clear();
    return;
  }

  if (Obj hd = g_host_digits.get()) show(go_of(hd), !on);
  if (Obj hob = g_host_online_box.get()) show(go_of(hob), on);

  std::string body;
  std::string hdr = has_srv ? "Server Room Code" : (on ? "Online Invite" : "LAN Room Code");
  if (on) {
    std::string c = read_host_code(page);
    std::string inv = mp_invite(c);
    if (s == MpOnline::Opening) {
      body = "Going online...\nAsking router to open port";
    } else if (s == MpOnline::Ready && !inv.empty()) {
      body = format_invite_two_lines(inv);
    } else if (s == MpOnline::Manual && !inv.empty()) {
      body = format_invite_two_lines(inv);
      hdr = "Forward TCP 27891";
    } else {
      body = "Preparing invite...";
    }
  }

  if (s != g_host_shown) {
    g_host_shown = s;
    if (Obj hp = g_host_pill.get()) draw_pill(hp, on);
    switch (s) {
      case MpOnline::Opening:
        rt_host_toast("Going online: asking router to open TCP 27891...");
        break;
      case MpOnline::Ready:
        rt_host_toast("You are online! " CCR_TAP " Share to send your invite.");
        break;
      case MpOnline::Manual:
        rt_host_toast("Forward TCP port 27891 on your router, then " CCR_TAP_LOWER " Share.");
        break;
      case MpOnline::Blocked:
        rt_host_toast("Friends can't reach you (CGNAT). Let a friend host.");
        break;
      case MpOnline::Failed:
        rt_host_toast("Could not go online. Check your internet connection.");
        break;
      default:
        break;
    }
  }

  if (Obj hh = g_host_header.get()) {
    show(go_of(hh), true);
    set_label(hh, hdr);
  }
  if (on && body != g_host_text_shown) {
    g_host_text_shown = body;
    if (Obj hob = g_host_online_box.get()) {
      if (Obj t = readout_text_in(hob)) setup_readout(t, body, 16.0f, 28.0f);
    }
  }
}

void update_join_ui(bool in_lobby) {
  std::string srv = mp_get_server();
  bool has_srv = !srv.empty();
  if (srv != g_server_shown) {
    g_server_shown = srv;
    g_server_dirty = true;
    g_join_dirty = true;
  }
  if (Obj jp = g_join_pill.get()) show(go_of(jp), !in_lobby && !has_srv);
  if (Obj sb = g_server_btn.get()) show(go_of(sb), !in_lobby);
  if (Obj nb = g_name_btn.get()) show(go_of(nb), !in_lobby);
  std::string cur_name = mp_get_player_name();
  if (cur_name != g_name_shown) {
    g_name_shown = cur_name;
    g_name_dirty = true;
  }
  if (g_name_dirty) {
    g_name_dirty = false;
    if (Obj nb = g_name_btn.get()) {
      if (Obj t = deep(nb, "[Text - RTLTMP] Join")) {
        place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid});
        setup_readout(t, cur_name.empty() ? "SET NAME" : ("NAME: " + cur_name), 14.0f, 24.0f);
      }
    }
  }
  if (in_lobby) {
    if (Obj ob = g_join_online_box.get()) show(go_of(ob), false);
    if (Obj pb = g_paste_btn.get()) show(go_of(pb), false);
    return;
  }
  bool show_online = !has_srv && g_join_online;
  if (Obj jd = g_join_digits.get()) show(go_of(jd), !show_online);
  if (Obj jb = g_join_btn.get()) show(go_of(jb), !show_online);
  if (Obj ob = g_join_online_box.get()) show(go_of(ob), show_online);
  if (Obj pb = g_paste_btn.get()) show(go_of(pb), show_online);

  if (g_server_dirty) {
    g_server_dirty = false;
    if (Obj jp = g_join_pill.get()) {
      place(jp, {{0.5f, 1}, {0.5f, 1}, {-110, -252}, {320, 56}, kMid});
    }
    if (Obj sb = g_server_btn.get()) {
      if (has_srv) {
        place(sb, {{0.5f, 1}, {0.5f, 1}, {0, -252}, {520, 60}, kMid});
      } else {
        place(sb, {{0.5f, 1}, {0.5f, 1}, {170, -252}, {200, 60}, kMid});
      }
      if (Obj t = deep(sb, "[Text - RTLTMP] Join")) {
        place(t, {{0, 0}, {1, 1}, {10, 0}, {-44, 0}, kMid});
        std::string txt = has_srv ? ("SERVER: " + srv) : "SERVER";
        setup_readout(t, txt, 14.0f, 26.0f);
      }
    }
  }

  if (!g_join_dirty) return;
  g_join_dirty = false;
  if (!has_srv) {
    if (Obj jp = g_join_pill.get()) draw_pill(jp, g_join_online);
    if (Obj ob = g_join_online_box.get()) {
      if (Obj t = readout_text_in(ob)) {
        setup_readout(t,
                      g_guest_invite_shown.empty() ? CCR_TAP " to type invite\nor press PASTE"
                                                   : g_guest_invite_shown,
                      18.0f, 28.0f);
      }
    }
  }
  if (Obj ji = g_join_info.get()) {
    if (has_srv) {
      setup_readout(ji, "Dedicated server: " + srv + " — enter a 4-letter code, Create a Game, or Quick Match.", 14.0f, 22.0f);
    } else if (g_join_online) {
      setup_readout(ji, CCR_TAP " the box to type an Online Invite, or " CCR_TAP_LOWER " PASTE.", 16.0f, 24.0f);
    } else {
      setup_readout(ji, "Same Wi-Fi? Enter a 4-letter code (Quick Match is LAN-only without a Server).", 14.0f, 22.0f);
    }
  }
}

}  // namespace

void rt_mp_ui_submit_invite(const char* text) {
  std::lock_guard<std::mutex> lk(g_pending_mtx);
  g_pending_invite = text ? text : "";
  g_has_pending_invite = true;
}

void rt_mp_ui_set_server(const char* addr) {
  std::lock_guard<std::mutex> lk(g_pending_mtx);
  g_pending_server = addr ? addr : "";
  g_has_pending_server = true;
}

void rt_mp_ui_set_name(const char* name) {
  std::lock_guard<std::mutex> lk(g_pending_mtx);
  g_pending_name = name ? name : "";
  g_has_pending_name = true;
}

void rt_mp_ui_tick() {
  static thread_local bool in_tick = false;
  if (in_tick) return;
  in_tick = true;

  if (mp_take_host_left()) {
    rt_host_toast("Host closed the lobby.");
  }
  if (mp_take_incompatible()) {
    rt_host_toast("Incompatible game rules. Update Re-United on both devices.");
  }

  Obj page = g_lobby.get();
  if (!page) {
    static int s_scan_skip = 0;
    if (++s_scan_skip < 5) {
      in_tick = false;
      return;
    }
    s_scan_skip = 0;
    page = find_active_game_lobby();
    if (!page) {
      g_decorated = false;
      in_tick = false;
      return;
    }
    g_lobby.set(page);
    g_decorated = false;
  }

  Obj go = go_of(page);
  if (!alive(go) || unbox<uint8_t>(call(go, "get_activeInHierarchy")) == 0) {
    g_lobby.clear();
    g_decorated = false;
    in_tick = false;
    return;
  }

  if (!g_decorated || !alive(g_join_pill.get())) {
    decorate(page);
  }
  bool in_lobby = flag(page, kInLobby);
  bool host = flag(page, kIsHost);

  std::string pending;
  bool have_pending = false;
  std::string pending_srv;
  bool have_pending_srv = false;
  std::string pending_name;
  bool have_pending_name = false;
  {
    std::lock_guard<std::mutex> lk(g_pending_mtx);
    if (g_has_pending_invite) {
      pending = std::move(g_pending_invite);
      g_has_pending_invite = false;
      have_pending = true;
    }
    if (g_has_pending_server) {
      pending_srv = std::move(g_pending_server);
      g_has_pending_server = false;
      have_pending_srv = true;
    }
    if (g_has_pending_name) {
      pending_name = std::move(g_pending_name);
      g_has_pending_name = false;
      have_pending_name = true;
    }
  }
  if (have_pending_name) {
    if (mp_set_player_name(pending_name)) {
      std::string n = mp_get_player_name();
      if (n.empty()) {
        rt_host_toast("Name reset to default");
      } else {
        rt_host_toast(("Name set to " + n).c_str());
      }
      g_name_dirty = true;
    } else {
      rt_host_toast("Please choose a different name.");
    }
  }
  if (have_pending_srv) {
    if (mp_set_server(pending_srv)) {
      std::string s = mp_get_server();
      if (s.empty()) {
        rt_host_toast("Cleared server — using built-in LAN / Online P2P");
      } else {
        rt_host_toast(("Dedicated server: " + s).c_str());
      }
      g_join_online = false;
      g_join_dirty = true;
      g_server_dirty = true;
    } else {
      rt_host_toast("Invalid server address. Use host or host:port.");
    }
  }
  if (have_pending && !in_lobby) {
    apply_invite_text(pending, true);
  }

  update_join_ui(in_lobby);
  update_host_ui(page, host);

  in_tick = false;
}
