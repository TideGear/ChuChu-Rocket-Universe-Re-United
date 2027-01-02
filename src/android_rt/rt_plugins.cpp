#include "rt_android.h"
#include "rt_profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

// -----------------------------------------------------------------------------
// Generic safe no-ops
// -----------------------------------------------------------------------------
static void noop_void() {}
static int ret_zero_i() { return 0; }
static int ret_one_i() { return 1; }
static float ret_zero_f() { return 0.0f; }
static void* ret_null() { return nullptr; }

// -----------------------------------------------------------------------------
// Hardlight.HLUnityCoreNativeBridge (Android local defaults)
// -----------------------------------------------------------------------------
static char* core_os() { return dup_cstr("Android"); }
static char* core_device_id() { return dup_cstr("android-local"); }
// The phone's language and region, set by UnityPlayerActivity before the game starts. The game picks its first language and
// the legal text from them. Same formats as Apple's: "de_CH", "de-CH" and "CH".
static std::string g_lang = "en", g_country = "US";
void rt_set_locale(const char* lang, const char* country) {
  if (lang && *lang) g_lang = lang;
  if (country && *country) g_country = country;
  rt_log("locale: %s_%s", g_lang.c_str(), g_country.c_str());
}
static char* core_locale() { return dup_cstr((g_lang + "_" + g_country).c_str()); }
static char* core_lang() { return dup_cstr((g_lang + "-" + g_country).c_str()); }
static char* core_country() { return dup_cstr(g_country.c_str()); }
static char* core_client_code() { return dup_cstr("1221323090"); }
static void core_log(const char* msg) { rt_log("HL: %s", msg ? msg : ""); }
static float core_px_from_unit(float v) { return v * 2.0f; }

// -----------------------------------------------------------------------------
// HLCloud.Plugin.Cloud_iOS (in-memory KV store; saves stay local in persistentDataPath)
// -----------------------------------------------------------------------------
static std::mutex g_kv_mtx;
static std::map<std::string, std::string> g_kv;

static std::string kv_get(const char* k) {
  std::lock_guard<std::mutex> lk(g_kv_mtx);
  auto it = g_kv.find(k ? k : "");
  return it == g_kv.end() ? std::string() : it->second;
}
static void kv_set(const char* k, const std::string& v) {
  std::lock_guard<std::mutex> lk(g_kv_mtx);
  g_kv[k ? k : ""] = v;
}
static float cloud_get_f(const char* k) { return strtof(kv_get(k).c_str(), nullptr); }
static void cloud_set_f(float v, const char* k) {
  char b[64];
  snprintf(b, sizeof(b), "%.9g", v);
  kv_set(k, b);
}
static int cloud_get_i(const char* k) { return atoi(kv_get(k).c_str()); }
static void cloud_set_i(int v, const char* k) { kv_set(k, std::to_string(v)); }
static int cloud_get_b(const char* k) { return atoi(kv_get(k).c_str()) != 0 ? 1 : 0; }
static void cloud_set_b(int v, const char* k) { kv_set(k, (v & 0xFF) ? "1" : "0"); }
static void cloud_remove(const char* k) {
  std::lock_guard<std::mutex> lk(g_kv_mtx);
  g_kv.erase(k ? k : "");
}

// Direct managed IL2CPP overrides for Cloud_iOS string methods (take/return System_String_o*)
static void* il_cloud_all_keys(void*) { return rt_il2cpp_string_new(""); }
static void* il_cloud_get_str(void* key_str) {
  char k[256];
  rt_il2cpp_string_to_utf8(key_str, k, sizeof(k));
  return rt_il2cpp_string_new(kv_get(k).c_str());
}
static void il_cloud_set_str(void* val_str, void* key_str) {
  char k[256], v[4096];
  rt_il2cpp_string_to_utf8(key_str, k, sizeof(k));
  rt_il2cpp_string_to_utf8(val_str, v, sizeof(v));
  kv_set(k, v);
}

// -----------------------------------------------------------------------------
// UnityEngine.SocialPlatforms.GameCenter.* internal calls (local profile)
// -----------------------------------------------------------------------------
void rt_register_extra_icalls(void (*add_fn)(const char*, void*)) {
  if (!add_fn) return;
#define GC "UnityEngine.SocialPlatforms.GameCenter."
  add_fn(GC "GameCenterPlatform::Authenticate", reinterpret_cast<void*>(gc_auth));
  add_fn(GC "GameCenterPlatform::GetAuthenticated", reinterpret_cast<void*>(ret_one_i));
  add_fn(GC "GameCenterPlatform::GetIsUnderage", reinterpret_cast<void*>(ret_zero_i));
  add_fn(GC "GameCenterPlatform::GetUserImage", reinterpret_cast<void*>(ret_null));
  add_fn(GC "GameCenterPlatform::InternalLoadAchievements", reinterpret_cast<void*>(noop_void));
  add_fn(GC "GameCenterPlatform::InternalReportProgress", reinterpret_cast<void*>(gc_report_progress));
  add_fn(GC "GameCenterPlatform::Internal_LoadUsers", reinterpret_cast<void*>(noop_void));
  // Unity reads all three IDs the first time it needs the local user. A missing one makes that first use fail.
  for (const char* id : {GC "GameCenterPlatform::Internal_UserID", GC "GameCenterPlatform::Internal_LegacyUserID", GC "GameCenterPlatform::Internal_UserGameID"})
    add_fn(id, reinterpret_cast<void*>(gc_user_id));
  add_fn(GC "GameCenterPlatform::Internal_UserName", reinterpret_cast<void*>(gc_user_name));
  add_fn(GC "GameCenterPlatform::Internal_ShowAchievementsUI", reinterpret_cast<void*>(rt_ach_open));
  add_fn(GC "GameCenterPlatform::ShowDefaultAchievementBanner", reinterpret_cast<void*>(noop_void));
  add_fn(GC "GcLeaderboard::GcLeaderboard_Dispose", reinterpret_cast<void*>(noop_void));
#undef GC
  add_fn("UnityEngine.iOS.Device::get_generation", reinterpret_cast<void*>(ret_zero_i));
}

// -----------------------------------------------------------------------------
// Install all 82 plugin / direct-ObjC / game-hook function pointers by original VA
// -----------------------------------------------------------------------------
static void* handler_for_va(uint64_t va) {
  switch (va) {
    // DeviceAccount / HLLogin / HLReportAchievement
    case 0xD15AC8: return reinterpret_cast<void*>(acct_id);
    case 0xD15C20: return reinterpret_cast<void*>(noop_void);          // HLLoginInitialise
    case 0xD16308: return reinterpret_cast<void*>(noop_void);          // HLRequestLogin
    case 0xD164A0: return reinterpret_cast<void*>(ret_one_i);          // HLIsLoggedIn
    case 0xD164B4: return reinterpret_cast<void*>(ret_zero_i);         // HLIsMultiplayerRestricted
    case 0xD164FC: return reinterpret_cast<void*>(ret_zero_i);         // HLIsLoginBusy
    case 0xD16508: return reinterpret_cast<void*>(ret_zero_i);         // HLIsUnderage
    case 0xD16550: return reinterpret_cast<void*>(acct_nick);          // HLGetAccountNickname
    case 0xD16604: return reinterpret_cast<void*>(acct_load_names);    // HLLoadAccountPlayerNames
    case 0xD168CC: return reinterpret_cast<void*>(ret_one_i);          // HLGetAchievementsLoaded
    case 0xD168D8: return reinterpret_cast<void*>(ach_get_progress);   // HLGetAchievementProgress
    case 0xD16AF0: return reinterpret_cast<void*>(acct_report_ach);    // HLReportAchievement

    // Hardlight.HLUnityCoreNativeBridge
    case 0xD17170: return reinterpret_cast<void*>(core_os);
    case 0xD17234: return reinterpret_cast<void*>(core_device_id);
    case 0xD17314: return reinterpret_cast<void*>(core_locale);
    case 0xD173E4: return reinterpret_cast<void*>(core_lang);
    case 0xD174AC: return reinterpret_cast<void*>(core_country);
    case 0xD1757C: return reinterpret_cast<void*>(core_client_code);
    case 0xD17624: return reinterpret_cast<void*>(ret_zero_i);      // DoesThisDeviceHaveANotch
    case 0xD17638: return reinterpret_cast<void*>(core_log);
    case 0xD176D8: return reinterpret_cast<void*>(core_px_from_unit);

    // GameCenterAccessPointPluginIOS
    case 0xD18BA8: return reinterpret_cast<void*>(gc_dashboard);    // ShowGameCenter
    case 0xD18F9C:
    case 0xD190D0:
    case 0xD19204:
    case 0xD19338: return reinterpret_cast<void*>(ret_zero_f);

    // HLCloud.Plugin.Cloud_iOS (native)
    case 0xD1AB18: return reinterpret_cast<void*>(ret_one_i);       // Synchronize
    case 0xD1AC50: return reinterpret_cast<void*>(noop_void);       // InitializeWithGameObjectName
    case 0xD1ACB4: return reinterpret_cast<void*>(cloud_get_f);
    case 0xD1AD2C: return reinterpret_cast<void*>(cloud_set_f);
    case 0xD1ADA0: return reinterpret_cast<void*>(cloud_get_i);
    case 0xD1AE10: return reinterpret_cast<void*>(cloud_set_i);
    case 0xD1AE84: return reinterpret_cast<void*>(cloud_get_b);
    case 0xD1AEF4: return reinterpret_cast<void*>(cloud_set_b);
    case 0xD1AF68: return reinterpret_cast<void*>(cloud_remove);

    // Direct _objc_* callers inside il2cpp (managed ABI)
    case 0x13FE56C: return reinterpret_cast<void*>(il_cloud_all_keys);
    case 0x13FE604: return reinterpret_cast<void*>(il_cloud_get_str);
    case 0x13FE69C: return reinterpret_cast<void*>(il_cloud_set_str);
    case 0x141FAC8:
    case 0x141FB2C:
    case 0x141FB40:
    case 0x141FBA4:
    case 0x14210D0:
    case 0x14210E4: return reinterpret_cast<void*>(ret_zero_i);     // unusable header/footer px
    case 0x1586744: return reinterpret_cast<void*>(ret_null);       // NSDictionaryToCs

    // SettingsPage.Action_OnBack -> StateMachine.SetState
    case 0xD776C4: return reinterpret_cast<void*>(ccr_settings_back);
    case 0xE0DEF8: return reinterpret_cast<void*>(ccr_hide_game_center);   // GameCenterAccessPointWrapper.Awake
    case 0xE38970: return reinterpret_cast<void*>(ccr_store_result);       // GameRuntimeManager.OnGameResult -> StoreGameResult

    // Not implemented on Android: local notifications, FairPlay, Share (replaced by rt_mp_ui), HealthMonitor, OutputPlugin and
    // the Game Center access point. Returning zero keeps callers that read a result from seeing a leftover register.
    default: return reinterpret_cast<void*>(ret_null);
  }
}

void rt_install_plugins(uint8_t* img_base, const CcrAndroidHeader* hdr) {
  const auto* vas = reinterpret_cast<const uint64_t*>(img_base + hdr->plugin_vas_va);
  auto* slots = reinterpret_cast<uint64_t*>(img_base + hdr->plugin_slots_va);
  for (uint32_t i = 0; i < hdr->nplugins; ++i) {
    slots[i] = reinterpret_cast<uint64_t>(handler_for_va(vas[i]));
  }
  rt_log("Installed %u plugin/objc/FairPlay handlers", hdr->nplugins);
}
