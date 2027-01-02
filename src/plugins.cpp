// Windows versions of the game's own Mac plugins (HLMacCore, macOSControllerPlugin) and of the Game Center calls
// that the Windows engine does not have.
//
// iCloud sync remains local (HLCloud_GetUserId returns null so saves stay in the ordinary save file), while local
// Game Center authentication is enabled so all 37 built-in achievements track, save to achievements.json, and open in
// the Settings > Achievements viewer.
#include "rt.h"
#include "achievements.h"
#include "game_addr.h"
#include <string_view>
#include <map>
#include <mutex>
#include <shlobj.h>
#include <xinput.h>
#include <math.h>
std::string rt_lang(); std::string rt_country();
void ach_init_load(); void ach_report(const char* raw_id, double progress); SV void* ach_build_gc_array();
static char* dup(const std::string& s) { char* p = (char*)malloc(s.size() + 1); memcpy(p, s.c_str(), s.size() + 1); return p; }

// ---------------------------------------------------------------- locale
static SV void core_init(const char*) {}
static SV char* core_locale() { return dup(rt_lang() + "_" + rt_country()); }
static SV char* core_lang() { return dup(rt_lang() + "-" + rt_country()); }
static SV char* core_country() { return dup(rt_country()); }
#ifdef CCR_GAME_130
static SV char* core_client() { return dup("1421343120"); }   // CFBundleVersion
#else
static SV char* core_client() { return dup("1419288110"); }
#endif

// ---------------------------------------------------------------- iCloud key-value store: same semantics as a Mac without an iCloud account (values last for the session)
static std::map<std::string, std::string> g_kv; static std::mutex g_kvm;
static std::string kv(const char* k) { std::lock_guard<std::mutex> l(g_kvm); auto i = g_kv.find(k ? k : ""); return i == g_kv.end() ? std::string() : i->second; }
static void kvs(const char* k, std::string v) { std::lock_guard<std::mutex> l(g_kvm); g_kv[k ? k : ""] = std::move(v); }
static SV void cl_connect(void*) {} static SV void cl_init(const char*) {} static SV char* cl_user() { return nullptr; } static SV int cl_sync() { return 1; }
static SV char* cl_gs(const char* k) { return dup(kv(k)); } static SV void cl_ss(const char* v, const char* k) { kvs(k, v ? v : ""); }
static SV float cl_gf(const char* k) { return strtof(kv(k).c_str(), nullptr); } static SV void cl_sf(float v, const char* k) { char b[40]; snprintf(b, 40, "%.9g", v); kvs(k, b); }
static SV int cl_gi(const char* k) { return atoi(kv(k).c_str()); } static SV void cl_si(int v, const char* k) { kvs(k, std::to_string(v)); }
static SV int cl_gb(const char* k) { return atoi(kv(k).c_str()) != 0; } static SV void cl_sb(int v, const char* k) { kvs(k, (v & 0xff) ? "1" : "0"); }
static SV void cl_remove(const char* k) { std::lock_guard<std::mutex> l(g_kvm); g_kv.erase(k ? k : ""); }
static SV char* cl_keys(const char* separator) { std::lock_guard<std::mutex> l(g_kvm); std::string all; for (auto& [k, v] : g_kv) { if (!all.empty()) all += separator ? separator : ","; all += k; } return dup(all); }

// ---------------------------------------------------------------- Game Center (local achievements & player names; iCloud stays off)
using AcctCb = SV void (*)(const char*, const char*, const char*);
static std::string g_acct_go;
static AcctCb g_acct_cb = nullptr;

static std::string sanitize_name(std::string s) {
  if (s.rfind("T:", 0) == 0) s.erase(0, 2);
  std::string out;
  for (unsigned char ch : s) {
    if (ch < 0x20 || ch == 0x7f || ch == ',' || ch == '|') continue;
    out.push_back((char)ch);
    if (out.size() >= 24) break;
  }
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

static std::wstring save_dir_w() {
  if (const wchar_t* e = _wgetenv(L"CCR_TEST_SAVE"); e && *e) return e;
  if (const wchar_t* e = _wgetenv(L"CCR_SAVE_DIR"); e && *e) return e;
  static const GUID kLocalAppDataLow = {0xA520A1A4, 0x1780, 0x4FF6, {0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16}};
  PWSTR p = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(kLocalAppDataLow, 0, nullptr, &p)) && p) {
    std::wstring d = std::wstring(p) + L"\\SEGA\\ChuChu Rocket! Universe";
    CoTaskMemFree(p);
    return d;
  }
  return L".";
}

static std::string player_display_name() {
  if (const wchar_t* env = _wgetenv(L"CCR_PLAYER_NAME"); env && *env) {
    std::string n = sanitize_name(rt_utf8(env));
    if (!n.empty()) return n;
  }
  std::wstring dir = save_dir_w();
  while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
  if (FILE* f = _wfopen((dir + L"\\player_name.txt").c_str(), L"rb")) {
    char buf[128] = {};
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[nr] = '\0';
    std::string n = sanitize_name(buf);
    if (!n.empty()) return n;
  }
  wchar_t wbuf[128] = {}; DWORD n = 128;
  if (GetUserNameW(wbuf, &n) && wbuf[0]) {
    std::string u = sanitize_name(rt_utf8(wbuf));
    if (!u.empty()) return u;
  }
  return "Player";
}

static SV void gc_login(const char* go_name, void* cb) {
  g_acct_go = go_name ? go_name : "";
  g_acct_cb = reinterpret_cast<AcctCb>(cb);
}
static SV void gc_names(const char* ids_csv) {
  if (!ids_csv || !*ids_csv || !g_acct_cb || g_acct_go.empty()) return;
  std::string out;
  const char* p = ids_csv;
  while (*p) {
    const char* comma = strchr(p, ',');
    std::string id(p, comma ? (size_t)(comma - p) : strlen(p));
    if (!id.empty()) {
      std::string disp = sanitize_name(id);
      if (disp.empty()) disp = "Player";
      if (!out.empty()) out += ',';
      out += id + '|' + disp;
    }
    if (!comma) break;
    p = comma + 1;
  }
  if (!out.empty()) g_acct_cb(g_acct_go.c_str(), "OnLoadAccountPlayerNames", out.c_str());
}
static SV char* gc_account_id() { return dup("T:" + player_display_name()); }
static SV void gc_page() { ach_ui_open(); }
static SV void gc_report(const char* id, float progress) { ach_report(id, (double)progress); }
static SV u8 e_false() { return 0; } static SV u8 e_true() { return 1; } static SV void e_void() {} static SV float e_zero() { return 0; } static SV void* e_null() { return nullptr; }
static SV void* gc_user_id() {
  using StrNew = SV void* (*)(const char*);
  return reinterpret_cast<StrNew>(img_export("_il2cpp_string_new"))(("T:" + player_display_name()).c_str());
}
static SV void* gc_user_name() {
  using StrNew = SV void* (*)(const char*);
  std::string name = player_display_name();
  return reinterpret_cast<StrNew>(img_export("_il2cpp_string_new"))(name.c_str());
}
static SV void e_auth() {
  ach_init_load();
  ((SV void (*)(int, void*, void*))(g_img + g_hdr->machHeader + at::AuthenticateCallback))(1, nullptr, nullptr); // AuthenticateCallbackWrapper: signed in locally
}
static SV void gc_load_achievements(void* callback) {
  ach_init_load();
  void* arr = ach_build_gc_array();
  if (!callback || !arr) return;
  auto* cb = static_cast<u8*>(callback);
  using Del1 = SV void (*)(void*, void*, void*);
  auto fn = *reinterpret_cast<Del1*>(cb + 0x10);
  if (fn) fn(*reinterpret_cast<void**>(cb + 0x20), arr, *reinterpret_cast<void**>(cb + 0x28));
}
static SV void gc_report_progress(void* id_str, double progress, void* callback) {
  if (id_str) {
    auto* s = static_cast<u8*>(id_str);
    int len = *reinterpret_cast<int*>(s + 0x10);
    if (len > 0 && len < 512) {
      std::wstring w(reinterpret_cast<const wchar_t*>(s + 0x14), (size_t)len);
      ach_report(rt_utf8(w.c_str()).c_str(), progress);
    }
  }
  if (callback) {
    auto* cb = static_cast<u8*>(callback);
    using DelBool = SV void (*)(void*, u8, void*);
    auto fn = *reinterpret_cast<DelBool*>(cb + 0x10);
    if (fn) fn(*reinterpret_cast<void**>(cb + 0x20), 1, *reinterpret_cast<void**>(cb + 0x28));
  }
}
struct Extra { const char* name; void* fn; };
#define GC "UnityEngine.SocialPlatforms.GameCenter."
static const Extra g_extra[] = {
  {GC "GameCenterPlatform::Authenticate", (void*)e_auth}, {GC "GameCenterPlatform::GetAuthenticated", (void*)e_true}, {GC "GameCenterPlatform::GetIsUnderage", (void*)e_false},
  {GC "GameCenterPlatform::GetUserImage", (void*)e_null}, {GC "GameCenterPlatform::InternalLoadAchievements", (void*)gc_load_achievements}, {GC "GameCenterPlatform::InternalReportProgress", (void*)gc_report_progress},
  {GC "GameCenterPlatform::Internal_LoadUsers", (void*)e_void}, {GC "GameCenterPlatform::Internal_UserID", (void*)gc_user_id}, {GC "GameCenterPlatform::Internal_LegacyUserID", (void*)gc_user_id}, {GC "GameCenterPlatform::Internal_UserGameID", (void*)gc_user_id}, {GC "GameCenterPlatform::Internal_UserName", (void*)gc_user_name},
  {GC "GameCenterPlatform::ShowDefaultAchievementBanner", (void*)e_void}, {GC "GcLeaderboard::GcLeaderboard_Dispose", (void*)e_void}};
void rt_extra_icalls(void (*add)(const char*, void*)) { for (auto& e : g_extra) add(e.name, e.fn); }

// ---------------------------------------------------------------- controllers
// The game's Mac binding is written for Apple's "extended gamepad" profile; every connected XInput pad is presented as one.
#ifdef CCR_TEST
extern int t_pads; extern XINPUT_GAMEPAD t_pad; void test_tick(); void* test_icall(std::string_view);
#endif
struct Pad { XINPUT_GAMEPAD now, prev; bool on; }; static Pad g_pad[4]; static int g_slot[4], g_npad; static u32 g_scan;
static bool focused() { DWORD p = 0; GetWindowThreadProcessId(GetForegroundWindow(), &p); return p == GetCurrentProcessId(); }
static void scan() {                                          // which XInput slots are in use; polling an empty slot is slow, so do it every two seconds
#ifdef CCR_TEST
  if (t_pads >= 0) { g_npad = t_pads; return; }
#endif
  u32 t = GetTickCount(); if (g_scan && t - g_scan < 2000) return; g_scan = t | 1; int n = 0;
  for (int i = 0; i < 4; i++) { XINPUT_STATE s; if (XInputGetState(i, &s) == ERROR_SUCCESS) g_slot[n++] = i; }
  if (n != g_npad) { rt_log("controllers connected: %d", n); memset(g_pad, 0, sizeof g_pad); } g_npad = n;
}
static void pad_read() {
#ifdef CCR_TEST
  test_tick(); if (t_pads >= 0) { g_npad = t_pads; g_pad[0].prev = g_pad[0].now; g_pad[0].now = t_pad; return; }
#endif
  scan(); bool f = focused();
  for (int i = 0; i < 4; i++) { Pad& p = g_pad[i]; p.prev = p.now; XINPUT_STATE s; p.on = i < g_npad && XInputGetState(g_slot[i], &s) == ERROR_SUCCESS; if (p.on && f) p.now = s.Gamepad; else memset(&p.now, 0, sizeof p.now); }
}
static float stick(SHORT a, SHORT b, int dead);
static SV void pad_update() {                                 // the game calls this once per frame
  pad_read(); const XINPUT_GAMEPAD& g = g_pad[0].now; float l = stick(g.sThumbLY, g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE), r = stick(g.sThumbRY, g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
  ach_ui_tick(g.wButtons, fabsf(r) > fabsf(l) ? r : l);
}
static bool button(const XINPUT_GAMEPAD& g, int key) {
  static const u16 m[12] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X};
  if (key < 330 || key >= 430) return false; int raw = (key - 330) % 20;   // KeyCode.JoystickButton0 = 330, Joystick1Button0 = 350, 20 per joystick
  if (raw == 0) return (g.wButtons & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) != 0;
  int b = raw - 4; if (b < 0 || b > 11) return false;
  if (b == 6) return g.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD; if (b == 7) return g.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD; return (g.wButtons & m[b]) != 0;
}
#ifdef CCR_TEST
bool test_pad_key(int k) { return button(g_pad[0].now, k); }
bool test_pad_down(int k) { return button(g_pad[0].now, k) && !button(g_pad[0].prev, k); }
bool test_pad_up(int k) { return !button(g_pad[0].now, k) && button(g_pad[0].prev, k); }
#endif
static SV int pad_key(int k, int i) { return i >= 0 && i < 4 && button(g_pad[i].now, k); }
static SV int pad_down(int k, int i) { return i >= 0 && i < 4 && button(g_pad[i].now, k) && !button(g_pad[i].prev, k); }
static SV int pad_up(int k, int i) { return i >= 0 && i < 4 && !button(g_pad[i].now, k) && button(g_pad[i].prev, k); }
static float stick(SHORT a, SHORT b, int dead) {              // one axis of a stick with a radial dead zone
  float x = a / 32767.f, y = b / 32767.f, m = sqrtf(x * x + y * y), d = dead / 32767.f; if (m <= d) return 0; float r = x / m * fminf(1.f, (m - d) / (1.f - d)); return fmaxf(-1.f, fminf(1.f, r));
}
static SV float pad_axis(const char* n, int i) {
  int j = 0, a = 0; if (!n || i < 0 || i > 3) return 0;
  if (sscanf(n, "Joystick %d Axis %d", &j, &a) != 2 && sscanf(n, "Axis %d", &a) != 1) return 0;
  const XINPUT_GAMEPAD& g = g_pad[i].now;
  switch (a) {
    case 1: {
      float dx = ((g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1.f : 0.f) - ((g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) ? 1.f : 0.f);
      float lx = stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
      return fabsf(dx) > fabsf(lx) ? dx : lx;
    }
    case 2: {
      float dy = ((g.wButtons & XINPUT_GAMEPAD_DPAD_UP) ? 1.f : 0.f) - ((g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) ? 1.f : 0.f);
      float ly = stick(g.sThumbLY, g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
      return fabsf(dy) > fabsf(ly) ? dy : ly;
    }
    case 3: return stick(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE); case 4: return stick(g.sThumbRY, g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    case 10: return g.bLeftTrigger / 255.f; case 11: return g.bRightTrigger / 255.f; case 8: case 9: case 12: case 13: case 14: case 15: return button(g, 350 + a);
  }
  return 0;
}
typedef SV u64 (*F)(u64, u64, u64, u64, u64, u64);
static SV void* joystick_names() {                             // string[]: the name the Mac binding asset lists for an Xbox pad
  static F arr = (F)img_export("_il2cpp_array_new"), str = (F)img_export("_il2cpp_string_new"), corlib = (F)img_export("_il2cpp_get_corlib"), cls = (F)img_export("_il2cpp_class_from_name");
  static u64 k = cls(corlib(0, 0, 0, 0, 0, 0), (u64)"System", (u64)"String", 0, 0, 0); scan(); u64 a = arr(k, g_npad, 0, 0, 0, 0);
  for (int i = 0; i < g_npad; i++) ((u64*)(a + 0x20))[i] = str((u64)"Xbox Wireless Controller", 0, 0, 0, 0, 0); return (void*)a;
}

static SV char* pad_names() { scan(); std::string all; for (int i = 0; i < g_npad; i++) { if (i) all += ','; all += "Xbox Wireless Controller"; } return dup(all); }   // 1.3.0 asks the plugin, not the engine

struct Point3 { float x, y, z; };
template<class T> static T game_method(size_t address) {
  return reinterpret_cast<T>(g_img + g_hdr->machHeader + address);
}

// Single-bracket UI selection: keep mouse hover and keyboard/gamepad selection mutually exclusive
// so menus never show two sets of corner brackets at once.
static bool is_selectable_interactable(u8* sel) {
  if (!sel || !*(void**)(sel + 0x10)) return false;
  u8* vt = *(u8**)sel;
  if (!vt) return false;
  return ((SV u8 (*)(void*, void*))(*(void**)(vt + at::kIsInteractable)))(sel, *(void**)(vt + at::kIsInteractable + 8)) != 0;
}
static bool is_hl_input_module(u8* im) {
  if (!im) return false;
  u8* ti = *(u8**)(g_img + g_hdr->machHeader + at::InputModuleClass);
  return ti && *(u8**)im == ti;
}
static void clear_pointer_hover(u8* keep_sel, u8* keep_go) {
  static bool clearing = false;
  if (clearing) return;
  clearing = true;
  u8* list = game_method<SV u8* (*)(void*)>(at::AllSelectables)(nullptr); // HLSelectable.get_AllSelectables
  if (list) {
    u8* items = *(u8**)(list + 0x10);
    int size = *(int*)(list + 0x18);
    if (items && size > 0 && size < 4096) {
      auto get_go = game_method<SV u8* (*)(void*, void*)>(at::GetGameObject);
      auto eval = game_method<SV void (*)(void*, void*)>(at::Evaluate);
      for (int i = 0; i < size; ++i) {
        u8* s = *(u8**)(items + 0x20 + i * 8);
        if (!s || s == keep_sel || !*(void**)(s + 0x10) || !s[at::kPointerInside]) continue;
        if (keep_go && get_go(s, nullptr) == keep_go) continue;
        s[at::kPointerInside] = 0;
        eval(s, nullptr);
      }
    }
  }
  clearing = false;
}
static void reevaluate_go(u8* target_go) {
  if (!target_go) return;
  u8* list = game_method<SV u8* (*)(void*)>(at::AllSelectables)(nullptr);
  if (!list) return;
  u8* items = *(u8**)(list + 0x10);
  int size = *(int*)(list + 0x18);
  if (!items || size <= 0 || size >= 4096) return;
  auto get_go = game_method<SV u8* (*)(void*, void*)>(at::GetGameObject);
  auto eval = game_method<SV void (*)(void*, void*)>(at::Evaluate);
  for (int i = 0; i < size; ++i) {
    u8* s = *(u8**)(items + 0x20 + i * 8);
    if (s && *(void**)(s + 0x10) && get_go(s, nullptr) == target_go) eval(s, nullptr);
  }
}
static void clear_selection(u8* es, u8* ev) {
  if (!es || game_method<SV u8 (*)(void*, void*)>(at::AlreadySelecting)(es, nullptr)) return;
  u8* old_cur = game_method<SV u8* (*)(void*, void*)>(at::CurrentSelected)(es, nullptr);
  if (!old_cur) return;
  game_method<SV void (*)(void*, void*, void*, void*)>(at::SetSelected)(es, nullptr, ev, nullptr);
  // EventSystem.SetSelectedGameObject fires OnDeselect BEFORE setting currentSelectedGameObject=null,
  // so re-evaluate the deselected HLSelectable now that currentSelectedGameObject is null.
  reevaluate_go(old_cur);
}
extern "C" __declspec(dllexport) SV u8 ccr_is_object_selected(u8* im, u8* go, void* method) {
  if (!im || !go) return 0;
  u8* es = game_method<SV u8* (*)(void*, void*)>(at::ModuleEventSystem)(im, nullptr); // BaseInputModule.get_eventSystem
  u8* cur = es ? game_method<SV u8* (*)(void*, void*)>(at::CurrentSelected)(es, nullptr) : nullptr;
  if (!cur) return 0;
  u8* saved = *(u8**)(im + at::kLastSelected);
  *(u8**)(im + at::kLastSelected) = cur;
  u8 res = game_method<SV u8 (*)(void*, void*, void*)>(at::IsObjectSelected)(im, go, method);
  *(u8**)(im + at::kLastSelected) = saved;
  return res;
}
extern "C" __declspec(dllexport) SV void ccr_selectable_pointer_enter(u8* sel, u8* ev) {
  if (sel && *(void**)(sel + 0x10)) {
    clear_pointer_hover(sel, nullptr);
    if (is_selectable_interactable(sel)) {
      u8* es = game_method<SV u8* (*)(void*)>(at::CurrentEventSystem)(nullptr); // EventSystem.get_current
      if (es) {
        u8* go = game_method<SV u8* (*)(void*, void*)>(at::GetGameObject)(sel, nullptr);
        u8* im = game_method<SV u8* (*)(void*, void*)>(at::CurrentInputModule)(es, nullptr);
        if (go && is_hl_input_module(im)) *(u8**)(im + at::kLastSelected) = go;
        clear_selection(es, ev);
      }
    }
  }
  game_method<SV void (*)(void*, void*)>(at::Evaluate)(sel, ev);
}
extern "C" __declspec(dllexport) SV void ccr_selectable_pointer_exit(u8* sel, u8* ev) {
  if (sel && *(void**)(sel + 0x10)) {
    u8* es = game_method<SV u8* (*)(void*)>(at::CurrentEventSystem)(nullptr);
    if (es) {
      u8* cur = game_method<SV u8* (*)(void*, void*)>(at::CurrentSelected)(es, nullptr);
      u8* go = game_method<SV u8* (*)(void*, void*)>(at::GetGameObject)(sel, nullptr);
      if (cur && go && cur == go) clear_selection(es, ev);
    }
  }
  game_method<SV void (*)(void*, void*)>(at::Evaluate)(sel, ev);
}
extern "C" __declspec(dllexport) SV void ccr_set_selected_object(u8* es, u8* selected, u8* pointer, void* method) {
  u8* old_cur = es ? game_method<SV u8* (*)(void*, void*)>(at::CurrentSelected)(es, nullptr) : nullptr;
  if (selected) clear_pointer_hover(nullptr, selected);
  game_method<SV void (*)(void*, void*, void*, void*)>(at::SetSelected)(es, selected, pointer, method);
  if (old_cur && old_cur != selected) reevaluate_go(old_cur);
}
extern "C" __declspec(dllexport) SV void ccr_process_mouse_event(u8* im, int id) {
  static bool has_prev = false;
  static Point3 prev_mouse{};
  Point3 now{};
  game_method<SV void (*)(Point3*, void*)>(at::MousePosition)(&now, nullptr);
  bool moved = has_prev && (fabsf(now.x - prev_mouse.x) >= 1.f || fabsf(now.y - prev_mouse.y) >= 1.f);
  has_prev = true;
  prev_mouse = now;
  game_method<SV void (*)(void*, int)>(at::ProcessMouseEvent)(im, id);
  if (!moved || !im) return;

  u8* list = game_method<SV u8* (*)(void*)>(at::AllSelectables)(nullptr);
  bool any_hovered = false;
  if (list) {
    u8* items = *(u8**)(list + 0x10);
    int size = *(int*)(list + 0x18);
    if (items && size > 0 && size < 4096) {
      for (int i = 0; i < size; ++i) {
        u8* s = *(u8**)(items + 0x20 + i * 8);
        if (s && *(void**)(s + 0x10) && s[at::kPointerInside]) { any_hovered = true; break; }
      }
    }
  }
  if (any_hovered) return;

  u8* focused = *(u8**)(im + at::kFocused); // m_CurrentFocusedGameObject
  if (focused && list) {
    u8* items = *(u8**)(list + 0x10);
    int size = *(int*)(list + 0x18);
    if (items && size > 0 && size < 4096) {
      auto get_go = game_method<SV u8* (*)(void*, void*)>(at::GetGameObject);
      auto orig_sel = game_method<SV u8 (*)(void*, void*, void*)>(at::IsObjectSelected);
      for (int i = 0; i < size; ++i) {
        u8* s = *(u8**)(items + 0x20 + i * 8);
        if (!is_selectable_interactable(s)) continue;
        u8* s_go = get_go(s, nullptr);
        if (!s_go) continue;
        u8* saved = *(u8**)(im + at::kLastSelected);
        *(u8**)(im + at::kLastSelected) = s_go;
        u8 match = orig_sel(im, focused, nullptr);
        *(u8**)(im + at::kLastSelected) = saved;
        if (match) {
          s[at::kPointerInside] = 1;
          ccr_selectable_pointer_enter(s, nullptr);
          return;
        }
      }
    }
  }
  clear_selection(game_method<SV u8* (*)(void*, void*)>(at::ModuleEventSystem)(im, nullptr), nullptr);
}

// The launcher creates the directory before starting the player. Leave Unity's
// normal path alone for direct launches.
static SV void* portable_save_path() {
  using StringNew = SV void* (*)(const char*);
  return ((StringNew)img_export("_il2cpp_string_new"))(rt_utf8(_wgetenv(L"CCR_SAVE_DIR")).c_str());
}
void* rt_override_icall(std::string_view n, void* t) {
  if (size_t p = n.find('('); p != n.npos) n = n.substr(0, p);
#ifdef CCR_TEST
  if (void* x = test_icall(n)) return x;
#endif
  if (n == "UnityEngine.Application::get_persistentDataPath" && _wgetenv(L"CCR_SAVE_DIR")) return (void*)portable_save_path;
  if (n == "UnityEngine.Input::GetJoystickNames") return (void*)joystick_names;
  if (n == "UnityEngine.SystemInfo::SupportsComputeShaders") return (void*)e_false;
  return t;
}
#define P(n, f) {"_" n, (void*)f}
const Sym g_plugins[] = {P("Unity_CoreInitialise", core_init), P("Unity_GetLocaleString", core_locale), P("Unity_GetLanguageCode", core_lang), P("Unity_GetISO2CountryCode", core_country), P("Unity_GetClientCode", core_client),
  P("ConnectCallback", cl_connect), P("HLCloud_InitializeWithGameObjectName", cl_init), P("HLCloud_GetUserId", cl_user), P("HLCloud_Synchronize", cl_sync), P("HLCloud_StringForKey", cl_gs), P("HLCloud_SetStringForKey", cl_ss),
  P("HLCloud_FloatForKey", cl_gf), P("HLCloud_SetFloatForKey", cl_sf), P("HLCloud_IntForKey", cl_gi), P("HLCloud_SetIntForKey", cl_si), P("HLCloud_BoolForKey", cl_gb), P("HLCloud_SetBoolForKey", cl_sb),
  P("HLLoginCallback", gc_login), P("HLLoadAccountPlayerNames", gc_names), P("HLGetAccountId", gc_account_id), P("HLShowAchievementPage", gc_page), P("HLReportAchievement", gc_report),
  P("GetKey", pad_key), P("GetKeyDown", pad_down), P("GetKeyUp", pad_up), P("GetAxisValue", pad_axis), P("UpdatePlugin", pad_update),
  // 1.3.0 asks this Apple library to check for an Apple Arcade subscription and closes if it cannot. SEGA's game left Apple Arcade in 2022, so
  // nobody can pass that check any more, and Windows has no such library. The port leaves the check out. The player's files are not changed.
  P("DoRegisterAppWithFairPlay", e_void),
  // Also 1.3.0. The engine's log bridge and Game Center's floating button have nothing to do here.
  P("HLCloud_RetrieveAllCloudKeys", cl_keys), P("HLCloud_RemoveForKey", cl_remove), P("GetControllerNamesNative", pad_names), P("HLIsMultiplayerRestricted", e_false), P("SetDevelopmentBuild", e_void), P("Unity_TestNativeLogError", e_void),
  P("Unity_ShowGameCenter", gc_page), P("Unity_IsAccessPointAvailable", e_false), P("Unity_IsAccessPointShown", e_false), P("Unity_IsPresentingGameCenter", e_false), P("Unity_ShowAccessPoint", e_void), P("Unity_HideAccessPoint", e_void), P("Unity_SetShowHighlights", e_void),
  P("Unity_GetAccessPointOriginX", e_zero), P("Unity_GetAccessPointOriginY", e_zero), P("Unity_GetAccessPointSizeWidth", e_zero), P("Unity_GetAccessPointSizeHeight", e_zero), {nullptr, nullptr}};
