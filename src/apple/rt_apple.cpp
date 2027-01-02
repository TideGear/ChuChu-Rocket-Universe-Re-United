// The host for the shared in-game UI (android_rt/rt_mp_ui.cpp, rt_ach_ui.cpp, rt_profile.cpp) inside the native iPhone/iPad game
// (arm64, iOS 1.3.0) and the native Mac game (x86_64, 1.2.1): it takes over Game Center with the local profile, gives the UI a
// tick between frames and supplies messages, text prompts, clipboard and sharing.
//
// System frameworks are used through the Objective-C runtime, looked up in the running game, which has them all loaded. The file
// therefore needs no SDK headers beyond libc.
#include "rt_apple.h"
#include "../android_rt/rt_android.h"
#include "../android_rt/rt_profile.h"
#include "../game_ui.h"
#include "../multiplayer.h"

#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <string>

uint8_t* g_img_base = nullptr;
extern void* g_canvas_set_mode;

void rt_log(const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  fprintf(stderr, "[ReUnited] %s\n", buf);
}

// Names carry the leading underscore of the symbol table, as on the other platforms.
void* rt_img_export(const char* name) {
  static void* image = [] {
    Dl_info di{};
    return dladdr(g_img_base, &di) ? dlopen(di.dli_fname, RTLD_LAZY | RTLD_NOLOAD) : nullptr;
  }();
  return image ? dlsym(image, name + 1) : nullptr;
}

// ---------------------------------------------------------------- Objective-C
namespace {
using Id = void*;
template <class R = Id, class... A> R send(Id self, const char* sel, A... a) {
  static void* msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
  static auto name = reinterpret_cast<void* (*)(const char*)>(dlsym(RTLD_DEFAULT, "sel_registerName"));
  return reinterpret_cast<R (*)(Id, void*, A...)>(msg)(self, name(sel), a...);
}
Id cls(const char* name) {
  static auto get = reinterpret_cast<Id (*)(const char*)>(dlsym(RTLD_DEFAULT, "objc_getClass"));
  return get(name);
}
Id ns(const std::string& s) {
  Id r = send(cls("NSString"), "stringWithUTF8String:", s.c_str());
  return r ? r : send(cls("NSString"), "string");
}
std::string from_ns(Id s) {
  const char* p = s ? send<const char*>(s, "UTF8String") : nullptr;
  return p ? p : "";
}
void on_main(dispatch_block_t work) { dispatch_async(dispatch_get_main_queue(), work); }

enum class Ask { Invite, Server, Name };
struct AskText { const char *title, *message, *hint, *save, *other; };
const AskText& ask_text(Ask a) {
  static const AskText t[] = {
      {"Enter Online Invite", "Type or paste your friend's Online Invite (dashes optional).", "ABCD-XXXXXX-XXXXXX-XXXXXX-XXXXXX", "Join", "Paste"},
      {"Dedicated Server", "Enter server IP or hostname (default port 27890). Choose Clear Server for built-in LAN / Online P2P.", "play.example.com:27890", "Save", "Clear Server"},
      {"Player Name", "Enter your multiplayer display name (max 24 chars).", "Player", "Save", "Reset"}};
  return t[(int)a];
}
void answer(Ask a, bool other, const std::string& typed) {
  switch (a) {
    case Ask::Invite: {
      char buf[2048] = "";
      if (other) rt_host_clipboard_get(buf, sizeof(buf));
      return rt_mp_ui_submit_invite(other ? buf : typed.c_str());
    }
    case Ask::Server: return rt_mp_ui_set_server(other ? "" : typed.c_str());
    case Ask::Name: return rt_mp_ui_set_name(other ? "" : typed.c_str());
  }
}

#ifdef __aarch64__
// ---------------------------------------------------------------- iPhone and iPad
struct CGRect64 { double x, y, w, h; };

Id top_controller() {
  Id app = send(cls("UIApplication"), "sharedApplication");
  Id window = send(app, "keyWindow");
  if (!window) window = send(send(app, "windows"), "firstObject");
  Id c = send(window, "rootViewController");
  while (Id over = send(c, "presentedViewController")) c = over;
  return c;
}
void ask(Ask a, std::string initial) {
  on_main(^{
    Id host = top_controller();
    if (!host) return;
    const AskText& t = ask_text(a);
    Id box = send(cls("UIAlertController"), "alertControllerWithTitle:message:preferredStyle:", ns(t.title), ns(t.message), (long)1);
    send<void>(box, "addTextFieldWithConfigurationHandler:", ^(Id field) {
      send<void>(field, "setText:", ns(initial));
      send<void>(field, "setPlaceholder:", ns(t.hint));
      send<void>(field, "setAutocorrectionType:", (long)1);   // no
      send<void>(field, "setAutocapitalizationType:", (long)(a == Ask::Invite ? 3 : 0));
      send<void>(field, "setClearButtonMode:", (long)1);
    });
    // The box owns the buttons and is alive while one is pressed, so a plain pointer is enough and no cycle is made.
    auto button = [](Id box, Ask a, const char* title, long style, int what) {   // by value: the block outlives this call
      Id action = send(cls("UIAlertAction"), "actionWithTitle:style:handler:", ns(title), style, ^(Id) {
        if (what < 2) answer(a, what == 1, from_ns(send(send(send(box, "textFields"), "firstObject"), "text")));
      });
      send<void>(box, "addAction:", action);
    };
    button(box, a, t.save, 0, 0);
    button(box, a, t.other, 0, 1);
    button(box, a, "Cancel", 1, 2);
    send<void>(host, "presentViewController:animated:completion:", box, (signed char)1, (Id) nullptr);
  });
}
#else
// ---------------------------------------------------------------- Mac
void ask(Ask a, std::string initial) {
  on_main(^{
    const AskText& t = ask_text(a);
    struct Rect { double x, y, w, h; };
    Id box = send(send(cls("NSAlert"), "alloc"), "init");
    send<void>(box, "setMessageText:", ns(t.title));
    send<void>(box, "setInformativeText:", ns(t.message));
    for (const char* b : {t.save, t.other, "Cancel"}) send(box, "addButtonWithTitle:", ns(b));
    Id field = send(send(cls("NSTextField"), "alloc"), "initWithFrame:", Rect{0, 0, 320, 24});
    send<void>(field, "setStringValue:", ns(initial));
    send<void>(field, "setPlaceholderString:", ns(t.hint));
    send<void>(box, "setAccessoryView:", field);
    send<void>(send(box, "window"), "setInitialFirstResponder:", field);
    long pressed = send<long>(box, "runModal") - 1000;         // NSAlertFirstButtonReturn
    std::string typed = from_ns(send(field, "stringValue"));
    send<void>(field, "release");
    send<void>(box, "release");
    if (pressed == 0 || pressed == 1) answer(a, pressed == 1, typed);
  });
}
#endif
} // namespace

// ---------------------------------------------------------------- what the shared UI asks of its host
bool rt_host_clipboard_get(char* out, size_t out_sz) {
#ifdef __aarch64__
  std::string s = from_ns(send(send(cls("UIPasteboard"), "generalPasteboard"), "string"));
#else
  std::string s = from_ns(send(send(cls("NSPasteboard"), "generalPasteboard"), "stringForType:", ns("public.utf8-plain-text")));
#endif
  snprintf(out, out_sz, "%s", s.c_str());
  return !s.empty();
}
bool rt_host_clipboard_set(const char* text, const char* toast) {
#ifdef __aarch64__
  send<void>(send(cls("UIPasteboard"), "generalPasteboard"), "setString:", ns(text));
#else
  Id board = send(cls("NSPasteboard"), "generalPasteboard");
  send<long>(board, "clearContents");
  if (!send<signed char>(board, "setString:forType:", ns(text), ns("public.utf8-plain-text"))) return false;
#endif
  if (toast) rt_host_toast(toast);
  return true;
}
// Apple has no toast, so messages use the game's own banner. The first sentence is the large line.
void rt_host_toast(const char* msg) {
  std::string s = msg ? msg : "", rest;
  if (s.empty()) return;
  size_t cut = std::string::npos, skip = 0;
  for (const char* end : {". ", "! ", ": "})
    if (size_t p = s.find(end); p < cut) cut = p, skip = strlen(end);
  if (cut != std::string::npos) rest = s.substr(cut + skip), s.resize(cut);
  if (!rest.empty() && rest[0] >= 'a' && rest[0] <= 'z') rest[0] -= 32;
  bool awards = s == "Achievements";
  ui_banner({awards ? -413680688 : 731893675, ""}, "", {0, awards ? rest : s}, {0, awards ? "" : rest}, awards ? "icon_award_star" : "icon_multiplayer_people");   // "Achievements" or "Play With Friends"
}
void rt_host_share_text(const char* text, const char* toast) {
  rt_host_clipboard_set(text, toast);
#ifdef __aarch64__
  std::string copy = text;
  on_main(^{
    Id host = top_controller();
    if (!host) return;
    Id items = send(cls("NSArray"), "arrayWithObject:", ns(copy));
    Id sheet = send(send(cls("UIActivityViewController"), "alloc"), "initWithActivityItems:applicationActivities:", items, (Id) nullptr);
    if (Id pop = send(sheet, "popoverPresentationController")) {   // an iPad shows it as a bubble, which needs a place
      Id view = send(host, "view");
      CGRect64 b = send<CGRect64>(view, "bounds");
      send<void>(pop, "setSourceView:", view);
      send<void>(pop, "setSourceRect:", CGRect64{b.w / 2, b.h / 2, 1, 1});
      send<void>(pop, "setPermittedArrowDirections:", (unsigned long)0);
    }
    send<void>(host, "presentViewController:animated:completion:", sheet, (signed char)1, (Id) nullptr);
    send<void>(sheet, "release");
  });
#endif
}
void rt_host_prompt_invite(const char* s) { ask(Ask::Invite, s ? s : ""); }
void rt_host_prompt_server(const char* s) { ask(Ask::Server, s ? s : ""); }
void rt_host_prompt_name(const char* s) { ask(Ask::Name, s ? s : ""); }

// ---------------------------------------------------------------- the tick
static bool g_menus = false;

static float stick_y() {
  Id pads = cls("GCController") ? send(cls("GCController"), "controllers") : nullptr;
  float best = 0;
  for (unsigned long i = 0, n = pads ? send<unsigned long>(pads, "count") : 0; i < n; ++i) {
    Id pad = send(send(pads, "objectAtIndex:", i), "extendedGamepad");
    if (!pad) continue;
    for (const char* part : {"leftThumbstick", "rightThumbstick", "dpad"}) {
      float y = send<float>(send(send(pad, part), "yAxis"), "value");
      if (y * y > best * best) best = y;
    }
  }
  return best * best < .04f ? 0 : best;
}
static void tick(void*) {
  static unsigned count = 0;
  if (count++ % 6 == 0) {                                      // ten times a second, as on Android
    rt_set_pad_y(stick_y());
    if (g_menus) rt_mp_ui_tick();
  }
  rt_ach_tick();
}
// The first native function the game calls proves that its runtime is up. From then on the main queue runs us between frames.
static void game_running() {
  static std::atomic<bool> started{false};
  if (started.exchange(true)) return;
  on_main(^{
    static auto resolve = reinterpret_cast<void* (*)(const char*)>(rt_img_export("_il2cpp_resolve_icall"));
    g_canvas_set_mode = resolve ? resolve("UnityEngine.Canvas::set_renderMode") : nullptr;
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / 60, NSEC_PER_MSEC);
    dispatch_source_set_event_handler_f(timer, tick);
    dispatch_resume(timer);
    rt_log("in-game menus ready");
  });
}

// ---------------------------------------------------------------- Game Center and account functions -> the local profile
static void h_void() { game_running(); }
static int h_yes() { return 1; }
static int h_no() { return 0; }
static void* h_null() { return nullptr; }
static void h_auth() { game_running(); gc_auth(); }

struct Handler { uint32_t at; void* fn; };
#define H(at, fn) {at, reinterpret_cast<void*>(fn)}
#ifdef __aarch64__
static constexpr uint32_t kTable = 0x6C00;
static const Handler kHooked[] = {                             // tools/apple_hooks.py writes these branches
    H(0xD15AC8, acct_id),          H(0xD15C20, h_void),  H(0xD16308, h_void),
    H(0xD164A0, h_yes),            H(0xD164B4, h_no),    H(0xD164FC, h_no),
    H(0xD16508, h_no),             H(0xD16550, acct_nick), H(0xD16604, acct_load_names),
    H(0xD168CC, h_yes),            H(0xD168D8, ach_get_progress), H(0xD16AF0, acct_report_ach),
    H(0xD18BA8, gc_dashboard),     H(0xD776C4, ccr_settings_back),
    H(0xE0DEF8, ccr_hide_game_center), H(0xE38970, ccr_store_result)};
static const Handler kPointers[] = {                           // where the game caches the engine functions it has looked up
    H(0x200DFC0, h_auth),          // GameCenterPlatform.Authenticate
    H(0x200DF68, h_yes),           // GetAuthenticated
    H(0x200DF90, h_no),            // GetIsUnderage
    H(0x200DF98, h_null),          // GetUserImage
    H(0x200DFF0, h_void),          // InternalLoadAchievements
    H(0x200DFE0, gc_report_progress),
    H(0x200E060, h_void),          // Internal_LoadUsers
    H(0x200DF78, gc_user_id),      H(0x200DF88, gc_user_id), H(0x200DF80, gc_user_id),   // Internal_UserID, LegacyUserID, UserGameID
    H(0x200DF70, gc_user_name),
    H(0x200E040, rt_ach_open),     // Internal_ShowAchievementsUI
    H(0x200E078, h_void),          // ShowDefaultAchievementBanner
    H(0x200E098, h_void)};         // GcLeaderboard_Dispose
#else
static void mac_login(const char*, void*) { game_running(); }
// The answer is an array of UnityEngine.SocialPlatforms.Impl.Achievement.
static void mac_load_achievements(uint8_t* callback) {
  static auto new_array = reinterpret_cast<uint8_t* (*)(void*, uint64_t)>(rt_img_export("_il2cpp_array_new"));
  static auto new_object = reinterpret_cast<uint8_t* (*)(void*)>(rt_img_export("_il2cpp_object_new"));
  static void* type = find_il2cpp_class("UnityEngine.SocialPlatforms.Impl", "Achievement");
  if (!callback || !type) return;
  auto list = ach_progress();
  uint8_t* array = new_array(type, list.size());
  for (size_t i = 0; i < list.size(); ++i) {
    uint8_t* a = new_object(type);
    reinterpret_cast<uint8_t**>(array + 0x20)[i] = a;
    a[0x10] = list[i].second >= 100;                           // m_Completed
    *reinterpret_cast<void**>(a + 0x20) = rt_il2cpp_string_new(list[i].first);
    *reinterpret_cast<double*>(a + 0x28) = list[i].second;
  }
  auto fn = *reinterpret_cast<void (**)(void*, void*, void*)>(callback + 0x10);
  if (fn) fn(*reinterpret_cast<void**>(callback + 0x20), array, *reinterpret_cast<void**>(callback + 0x28));
}
static constexpr uint32_t kTable = 0xD40;
static const Handler kHooked[] = {H(0x2C77D1, ccr_settings_back)};
static const Handler kPointers[] = {
    H(0x1888980, mac_login),       // HLLoginCallback
    H(0x1888988, acct_load_names), // HLLoadAccountPlayerNames
    H(0x1888990, acct_id),         // HLGetAccountId
    H(0x1888998, rt_ach_open),     // HLShowAchievementPage
    H(0x1888830, acct_report_ach), H(0x18889A0, acct_report_ach),   // HLReportAchievement
    H(0x1890620, h_auth),          // GameCenterPlatform.Authenticate
    H(0x1890628, h_yes),           // GetAuthenticated
    H(0x1890640, h_no),            // GetIsUnderage
    H(0x1890648, h_null),          // GetUserImage
    H(0x1890650, mac_load_achievements),
    H(0x1890658, gc_report_progress),
    H(0x1890660, h_void),          // Internal_LoadUsers
    H(0x1890638, gc_user_id),
    H(0x1890630, gc_user_name),
    H(0x1890668, h_void),          // ShowDefaultAchievementBanner
    H(0x1890678, h_void)};         // GcLeaderboard_Dispose
#endif
#undef H

// Called for every image the system loads, before the image's own code runs. Every address above belongs to one exact version of
// the game: tools/apple_hooks.py writes its table only into that version, so the table's presence is the check.
static void image_loaded(const struct mach_header* mh, intptr_t) {
  Dl_info di{};
  if (g_img_base || !dladdr(mh, &di) || !di.dli_fname) return;
  const char* slash = strrchr(di.dli_fname, '/');
  const char* file = slash ? slash + 1 : di.dli_fname;
#ifdef __aarch64__
  if (strcmp(file, "UnityFramework") != 0) return;
#else
  if (strcmp(file, "GameAssembly.dylib") != 0) return;
#endif
  auto* base = reinterpret_cast<uint8_t*>(const_cast<mach_header*>(mh));
  const uint8_t* table = base + kTable;
  if (memcmp(table, "CCR-REUNITED-1\0", 16) != 0) {
    rt_log("%s was not prepared by the patcher: no in-game menus or achievements", file);
    return;
  }
  g_img_base = base;
  uint32_t count;
  memcpy(&count, table + 16, 4);
  auto* pairs = reinterpret_cast<const uint32_t*>(table + 24);
  for (const Handler& h : kHooked) {
    bool found = false;
    for (uint32_t i = 0; i < count && !found; ++i)
      if (pairs[2 * i] == h.at) *reinterpret_cast<void**>(base + pairs[2 * i + 1]) = h.fn, found = true;
    if (!found) rt_log("no branch at %x", h.at);
  }
  for (const Handler& h : kPointers) *reinterpret_cast<void**>(base + h.at) = h.fn;
}

std::string apple_save_dir() {
  const char* home = getenv("HOME");
  if (!home || !*home) return "";
#ifdef __aarch64__
  std::string dir = std::string(home) + "/Documents";
#else
  std::string dir = std::string(home) + "/Library/Application Support/ChuChu Rocket Universe Re-United";
#endif
  mkdir(dir.c_str(), 0755);
  return dir;
}

void apple_install(const std::string& save_dir, bool menus) {
  g_menus = menus;
  rt_plugins_set_save_dir(save_dir.c_str());
  _dyld_register_func_for_add_image(image_loaded);
}
