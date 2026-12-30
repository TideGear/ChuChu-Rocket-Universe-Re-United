// The Achievements page and unlock banner on Android, iPhone/iPad and Mac: the Windows implementation, compiled for each game.
#include "../achievements_ui.cpp"
#include "rt_profile.h"
#include <atomic>

void* g_canvas_set_mode = nullptr;   // Unity's Canvas::set_renderMode. iPhone builds of Unity lack it
void mp_ui_tick() {}                 // the multiplayer UI has its own tick (rt_mp_ui.cpp)

void* find_il2cpp_class(const char* ns, const char* name) {
  static auto domain = api<void* (*)()>("_il2cpp_domain_get");
  static auto assemblies = api<void** (*)(void*, size_t*)>("_il2cpp_domain_get_assemblies");
  static auto image_of = api<void* (*)(void*)>("_il2cpp_assembly_get_image");
  static auto from_name = api<void* (*)(void*, const char*, const char*)>("_il2cpp_class_from_name");
  if (!domain || !assemblies || !image_of || !from_name) return nullptr;
  size_t count = 0;
  void** list = assemblies(domain(), &count);
  for (size_t i = 0; i < count; ++i) {
    void* img = image_of(list[i]);
    if (void* cls = img ? from_name(img, ns, name) : nullptr) return cls;
  }
  return nullptr;
}

static bool g_busy = false;          // building UI makes Unity call back into rt_ach_tick()

static std::atomic<float> g_pad_y{0};
void rt_set_pad_y(float y) { g_pad_y = y; }

// The answer to HLLoadAccountPlayerNames, which the original sends to the account object as a Unity message.
static void deliver_player_names() {
  std::string names = acct_take_names();
  if (!names.empty()) each_loaded("", "DeviceAccount", [&](Obj o) { call(o, "OnLoadAccountPlayerNames", {str(names)}); return true; });
}

#ifdef CCR_GAME_130
// Each of the game's achievements watches the progress object of one constellation or level. Loading a save replaces those
// objects, and in version 1.3.0 that happens after AchievementManager has started, so nothing unlocks until the next launch.
// When they no longer match, this makes AchievementManager start over, with the steps of its own shutdown and startup.
static void refresh_achievements() {
  constexpr u32 kStateClass = 0x1e75af8, kGetManager = 0x12ba6bc, kGetManagerMethod = 0x1e86758, kGraphsInOrder = 0xe68c00, kGetGraphState = 0xe65e0c,
                kListClear = 0x11641f4, kListClearMethod = 0x1e829b8, kAdd = 0xd3ec70, kOnLogin = 0xd3f154;
  constexpr int kNoAchievement = static_cast<int>(0xb6fa1284);
  auto ready = [](u32 at) { void* p = *game<void**>(at); return reinterpret_cast<uintptr_t>(p) & 1 ? nullptr : static_cast<Obj>(p); };   // odd: not loaded yet
  auto ref = [](Obj o, int at) { return *reinterpret_cast<Obj*>(o + at); };
  auto num = [](Obj o, int at) { return *reinterpret_cast<int*>(o + at); };
  auto item = [&](Obj list, int i) { return ref(ref(list, 0x10), 0x20 + 8 * i); };
  Obj cls = ready(kStateClass), statics = cls ? ref(cls, 0xb8) : nullptr, get_method = ready(kGetManagerMethod), clear_method = ready(kListClearMethod);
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
  Obj metagame = game<Obj (*)(Obj, void*)>(kGetManager)(system, get_method);
  if (!metagame || !ref(metagame, 0x10) || !ref(metagame, 0x18)) return;

  // The first achievement belongs to the first constellation that has one.
  Obj graphs = game<Obj (*)(Obj, void*)>(kGraphsInOrder)(ref(metagame, 0x10), nullptr), current = nullptr;
  for (int i = 0, n = graphs ? num(graphs, 0x18) : 0; i < n && !current; i++)
    if (Obj g = item(graphs, i); num(g, 0x50) != kNoAchievement) current = game<Obj (*)(Obj, int, void*)>(kGetGraphState)(ref(metagame, 0x18), num(g, 0x18), nullptr);
  if (!current || ref(item(list, 0), 0x38) == current) return;

  for (int i = 0; i < num(list, 0x18); i++) {
    Obj a = item(list, i), k = ref(a, 0);
    reinterpret_cast<void (*)(Obj, void*)>(ref(k, 0x1b8))(a, ref(k, 0x1c0));       // OnDestroy: stop listening
  }
  game<void (*)(Obj, void*)>(kListClear)(list, clear_method);
  game<void (*)(Obj, void*)>(kAdd)(manager, nullptr);
  game<void (*)(Obj, void*)>(kOnLogin)(manager, nullptr);                          // reports what is already complete
  rt_log("achievements: watching the loaded save");
}

// Replaces GameCenterAccessPointWrapper.Awake, on the title and pause screens. There is no Game Center here, and Settings has the
// achievements, so the button and the outline behind it are switched off. Without its Awake the wrapper counts Game Center as
// unavailable and does nothing more.
extern "C" void ccr_hide_game_center(uint8_t* wrapper, void*) {
  for (int at : {0x20, 0x30})                                                      // m_buttonCanvasGroup, m_highlightCanvasGroup
    if (Obj group = *reinterpret_cast<Obj*>(wrapper + at); alive(group)) show(go_of(group), false);
}
#else
static void refresh_achievements() {}
#endif

void rt_ach_open() {
  if (g_busy) { rt_log("achievements: opened while busy"); return; }
  g_busy = true;
  ach_ui_open();
  g_busy = false;
}

// Called after engine-to-game calls on the main thread, so several times a frame. Runs once a frame.
void rt_ach_tick() {
  static int last = -1;
  if (g_busy) return;
  g_busy = true;
  int frame = unbox<int>(scall("UnityEngine", "Time", "get_frameCount"), last);
  if (frame != last) {
    last = frame;
    deliver_player_names();
    static int next = 0;
    if (frame >= next) next = frame + 60, refresh_achievements();
    ach_ui_tick(0, g_pad_y);
  }
  g_busy = false;
}
