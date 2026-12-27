// Windows versions of the game's own Mac plugins (HLMacCore, macOSControllerPlugin) and of the Game Center calls
// that the Windows engine does not have.
//
// The game treats "not signed in to Game Center / iCloud" as a normal state, so that is what is reported: progress is
// kept in the ordinary save file, and the achievements button hides itself.
#include "rt.h"
#include <string_view>
#include <map>
#include <mutex>
#include <xinput.h>
#include <math.h>
std::string rt_lang(); std::string rt_country();
static char* dup(const std::string& s) { char* p = (char*)malloc(s.size() + 1); memcpy(p, s.c_str(), s.size() + 1); return p; }

// ---------------------------------------------------------------- locale
static SV void core_init(const char*) {}
static SV char* core_locale() { return dup(rt_lang() + "_" + rt_country()); }
static SV char* core_lang() { return dup(rt_lang() + "-" + rt_country()); }
static SV char* core_country() { return dup(rt_country()); }
static SV char* core_client() { return dup("1419288110"); }   // CFBundleVersion

// ---------------------------------------------------------------- iCloud key-value store: same semantics as a Mac without an iCloud account (values last for the session)
static std::map<std::string, std::string> g_kv; static std::mutex g_kvm;
static std::string kv(const char* k) { std::lock_guard<std::mutex> l(g_kvm); auto i = g_kv.find(k ? k : ""); return i == g_kv.end() ? std::string() : i->second; }
static void kvs(const char* k, std::string v) { std::lock_guard<std::mutex> l(g_kvm); g_kv[k ? k : ""] = std::move(v); }
static SV void cl_connect(void*) {} static SV void cl_init(const char*) {} static SV char* cl_user() { return nullptr; } static SV int cl_sync() { return 1; }
static SV char* cl_gs(const char* k) { return dup(kv(k)); } static SV void cl_ss(const char* v, const char* k) { kvs(k, v ? v : ""); }
static SV float cl_gf(const char* k) { return strtof(kv(k).c_str(), nullptr); } static SV void cl_sf(float v, const char* k) { char b[40]; snprintf(b, 40, "%.9g", v); kvs(k, b); }
static SV int cl_gi(const char* k) { return atoi(kv(k).c_str()); } static SV void cl_si(int v, const char* k) { kvs(k, std::to_string(v)); }
static SV int cl_gb(const char* k) { return atoi(kv(k).c_str()) != 0; } static SV void cl_sb(int v, const char* k) { kvs(k, (v & 0xff) ? "1" : "0"); }

// ---------------------------------------------------------------- Game Center
static SV void gc_login(const char*, void*) {} static SV void gc_names(const char*) {} static SV void gc_page() {} static SV void gc_report(const char*, float) {}
static SV u8 e_false() { return 0; } static SV void e_void() {} static SV void* e_null() { return nullptr; }
static SV void e_auth() { ((SV void (*)(int, void*, void*))(g_img + 0x12d1530 + 0x1000))(0, nullptr, nullptr); }  // GameCenterPlatform.AuthenticateCallbackWrapper: "not signed in"
struct Extra { const char* name; void* fn; };
#define GC "UnityEngine.SocialPlatforms.GameCenter."
static const Extra g_extra[] = {
  {GC "GameCenterPlatform::Authenticate", (void*)e_auth}, {GC "GameCenterPlatform::GetAuthenticated", (void*)e_false}, {GC "GameCenterPlatform::GetIsUnderage", (void*)e_false},
  {GC "GameCenterPlatform::GetUserImage", (void*)e_null}, {GC "GameCenterPlatform::InternalLoadAchievements", (void*)e_void}, {GC "GameCenterPlatform::InternalReportProgress", (void*)e_void},
  {GC "GameCenterPlatform::Internal_LoadUsers", (void*)e_void}, {GC "GameCenterPlatform::Internal_UserID", (void*)e_null}, {GC "GameCenterPlatform::Internal_UserName", (void*)e_null},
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
static SV void pad_update() {
#ifdef CCR_TEST
  test_tick(); if (t_pads >= 0) { g_npad = t_pads; g_pad[0].prev = g_pad[0].now; g_pad[0].now = t_pad; return; }
#endif
  scan(); bool f = focused();
  for (int i = 0; i < 4; i++) { Pad& p = g_pad[i]; p.prev = p.now; XINPUT_STATE s; p.on = i < g_npad && XInputGetState(g_slot[i], &s) == ERROR_SUCCESS; if (p.on && f) p.now = s.Gamepad; else memset(&p.now, 0, sizeof p.now); }
}
static bool button(const XINPUT_GAMEPAD& g, int key) {
  static const u16 m[12] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X};
  if (key < 350 || key >= 430) return false; int b = (key - 350) % 20 - 4; if (b < 0 || b > 11) return false;   // KeyCode.Joystick1Button0 = 350, 20 per joystick
  if (b == 6) return g.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD; if (b == 7) return g.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD; return g.wButtons & m[b];
}
static SV int pad_key(int k, int i) { return i >= 0 && i < 4 && button(g_pad[i].now, k); }
static SV int pad_down(int k, int i) { return i >= 0 && i < 4 && button(g_pad[i].now, k) && !button(g_pad[i].prev, k); }
static SV int pad_up(int k, int i) { return i >= 0 && i < 4 && !button(g_pad[i].now, k) && button(g_pad[i].prev, k); }
static float stick(SHORT a, SHORT b, int dead) {              // one axis of a stick with a radial dead zone
  float x = a / 32767.f, y = b / 32767.f, m = sqrtf(x * x + y * y), d = dead / 32767.f; if (m <= d) return 0; float r = x / m * fminf(1.f, (m - d) / (1.f - d)); return fmaxf(-1.f, fminf(1.f, r));
}
static SV float pad_axis(const char* n, int i) {
  int j, a; if (!n || i < 0 || i > 3 || sscanf(n, "Joystick %d Axis %d", &j, &a) != 2) return 0; const XINPUT_GAMEPAD& g = g_pad[i].now;
  switch (a) {
    case 1: return stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE); case 2: return stick(g.sThumbLY, g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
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

// Mouse aim + keyboard direction. Use the game's projection, camera-relative
// exit selection and normal command path for both puzzles and network play.
struct Point2 { float x, y; };
struct Point3 { float x, y, z; };
template<class T> static T game_method(size_t address) {
  return reinterpret_cast<T>(g_img + g_hdr->machHeader + address);
}
extern "C" __declspec(dllexport) SV void ccr_gameplay_update(u8* manager, void* method) {
  using Button = SV u8 (*)(int, void*);
  auto held = game_method<Button>(0x9e7820);
  // Replace only the keyboard camera vector. Sticks and pointer gestures
  // arrive separately through OnCameraMultiAxis and OnMultiTouch.
  auto key = [&](int k) { return held(k, nullptr) != 0; };
  bool shift = key(303) || key(304);
  Point2 camera{float(key('e') - key('q')), 0};
  if (shift) {
    camera.x += (key('d') || key(275)) - (key('a') || key(276));
    camera.y = (key('w') || key(273)) - (key('s') || key(274));
  }
  camera.x = fminf(1, fmaxf(-1, camera.x));
  memcpy(manager + 0x50, &camera, sizeof(camera));
  manager[0x4c] = camera.x != 0 || camera.y != 0;
  game_method<SV void (*)(void*, void*)>(0x43a6b0)(manager, method);
  auto* game = *(u8**)(manager + 0x38);
  auto* controller = *(u8**)(manager + 0x40);
  if (!game || !controller || *(u8**)(controller + 0x50) != game) return;
  auto down = game_method<Button>(0x9e78e0);
  Point2 dir{};
  if (down('w', nullptr) || down(273, nullptr)) dir.y = 1;
  else if (down('s', nullptr) || down(274, nullptr)) dir.y = -1;
  else if (down('a', nullptr) || down(276, nullptr)) dir.x = -1;
  else if (down('d', nullptr) || down(275, nullptr)) dir.x = 1;
  else return;
  for (int key = 303; key <= 310; ++key) if (held(key, nullptr)) return;
  if (game_method<Button>(0x9e7a60)(0, nullptr)) return;
  if (!game_method<SV u8 (*)(void*, void*)>(0x3b61b0)(game, nullptr)) return;
  Point3 pos{};
  game_method<SV void (*)(Point3*, void*)>(0x9e7e80)(&pos, nullptr);
  void* node = game_method<SV void* (*)(void*, Point3, void*)>(0x5b6290)(controller, pos, nullptr);
  if (!node) return;
  int id = game_method<SV int (*)(void*, void*)>(0x68ea80)(node, nullptr);
  auto place = game_method<SV u8 (*)(void*, int, Point2, void*)>(0x3b75c0);
  bool ok = place(game, id, dir, nullptr);
#ifdef CCR_TEST
  rt_log("hover arrow node=%d direction=%g,%g placed=%d", id, dir.x, dir.y, ok);
#else
  (void)ok;
#endif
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
  P("HLLoginCallback", gc_login), P("HLLoadAccountPlayerNames", gc_names), P("HLGetAccountId", cl_user), P("HLShowAchievementPage", gc_page), P("HLReportAchievement", gc_report),
  P("GetKey", pad_key), P("GetKeyDown", pad_down), P("GetKeyUp", pad_up), P("GetAxisValue", pad_axis), P("UpdatePlugin", pad_update), {nullptr, nullptr}};
