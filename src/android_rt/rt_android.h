#pragma once
#include <stddef.h>
#include <stdint.h>

// Shared ABI between tools/recomp_ios_android.py (libil2cpp.so) and libccr_android_rt.so.
struct CcrBind {
  uint64_t slot_va;
  uint64_t name_off;
  int64_t addend;
};

struct CcrExport {
  uint64_t name_off;
  uint64_t va;
};

struct CcrAndroidHeader {
  uint32_t magic;      // 0x41524343 ("CCRA")
  uint32_t version;    // 1
  uint32_t nbinds;
  uint32_t ninits;
  uint32_t nexports;
  uint32_t nplugins;
  uint64_t il2cpp_va;
  uint64_t il2cpp_size;
  uint64_t binds_va;
  uint64_t strs_va;
  uint64_t inits_va;
  uint64_t exports_va;
  uint64_t plugin_vas_va;
  uint64_t plugin_slots_va;
  uint64_t orig_il2cpp_init;
  uint64_t orig_il2cpp_set_data_dir;
  uint64_t orig_il2cpp_add_internal_call;
  uint64_t orig_il2cpp_resolve_icall;
  uint64_t orig_il2cpp_shutdown;
};

static_assert(sizeof(CcrAndroidHeader) == 128, "CcrAndroidHeader size mismatch");

struct CcrSym {
  const char* name;
  void* addr;
};

extern const CcrSym g_darwin_syms[];
extern const CcrSym g_cxx_syms[];
extern const CcrSym g_net_syms[];

extern uint8_t* g_img_base;
extern const CcrAndroidHeader* g_hdr;

void rt_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void* rt_img_export(const char* name);
void rt_install_plugins(uint8_t* img_base, const CcrAndroidHeader* hdr);
void rt_plugins_set_save_dir(const char* dir);
void rt_set_streaming_assets_dir(const char* dir);
void rt_set_game_save_dir(const char* dir);                        // what the game sees as Application.persistentDataPath
void rt_register_extra_icalls(void (*add_fn)(const char*, void*));
void* rt_il2cpp_string_new(const char* utf8);
void rt_il2cpp_string_to_utf8(const void* str_obj, char* out, size_t out_sz);

// Achievements page and banner (implemented in rt_ach_ui.cpp from ../achievements_ui.cpp)
void rt_ach_open();
void rt_ach_tick();
extern "C" void ccr_settings_back(void* machine, int state, int force, void* a, void* b, void* method);
extern "C" void ccr_hide_game_center(uint8_t* wrapper, void* method);
extern "C" void ccr_store_result(uint8_t* manager, uint8_t* result, void* method);
extern void* g_canvas_set_mode;

void rt_set_locale(const char* lang, const char* country);
void rt_set_pad_y(float y);                                  // a controller stick, up = 1; scrolls the Achievements page

// The Apple Arcade intro, played by Android itself (IntroVideo.java)
bool rt_intro_play();
void rt_intro_stop();
void rt_intro_finished();                                    // any thread

// Networking interception hooks (implemented in rt_net.cpp, called from rt_darwin.cpp)
int rt_net_getaddrinfo(const char* node, const char* service, const void* hints, void** res);
int rt_net_connect(int fd, const void* darwin_addr, uint32_t addrlen);

// Clipboard, messages, sharing and text prompts: rt_net.cpp on Android, ../apple/rt_apple.cpp on iPhone, iPad and Mac
bool rt_host_clipboard_get(char* out, size_t out_sz);
bool rt_host_clipboard_set(const char* text, const char* toast);
void rt_host_toast(const char* msg);
void rt_host_share_text(const char* text, const char* toast);
void rt_host_prompt_invite(const char* current_text);
void rt_host_prompt_server(const char* current_server);
void rt_host_prompt_name(const char* current_name);

// In-game LAN / ONLINE multiplayer UI (implemented in rt_mp_ui.cpp)
void rt_mp_ui_tick();
void rt_mp_ui_submit_invite(const char* text);
void rt_mp_ui_set_server(const char* addr);
void rt_mp_ui_set_name(const char* name);
