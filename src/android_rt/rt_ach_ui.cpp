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
    ach_ui_tick(0, g_pad_y);
  }
  g_busy = false;
}
