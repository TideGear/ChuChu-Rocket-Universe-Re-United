#include "rt_android.h"

#include <stdlib.h>
#include <string.h>

#include <map>
#include <mutex>
#include <string>

static char* dup_cstr(const char* s) {
  size_t n = strlen(s ? s : "");
  char* p = static_cast<char*>(malloc(n + 1));
  if (p) memcpy(p, s ? s : "", n + 1);
  return p;
}

// -----------------------------------------------------------------------------
// Generic safe no-ops
// -----------------------------------------------------------------------------
static void noop_void() {}
static int ret_zero_i() { return 0; }
static int ret_one_i() { return 1; }
static float ret_zero_f() { return 0.0f; }
static double ret_zero_d() { return 0.0; }
static void* ret_null() { return nullptr; }

// -----------------------------------------------------------------------------
// DeviceAccount / HLLogin / HLReportAchievement (local profile, matches Windows)
// -----------------------------------------------------------------------------
static char* acct_id() { return dup_cstr("local"); }
static char* acct_nick() { return dup_cstr("Player"); }
static void acct_report_ach(const char* id, float progress) {
  rt_log("achievement: %s = %.2f", id ? id : "(null)", progress);
}

// -----------------------------------------------------------------------------
// Hardlight.HLUnityCoreNativeBridge (Android local defaults)
// -----------------------------------------------------------------------------
static char* core_os() { return dup_cstr("Android"); }
static char* core_device_id() { return dup_cstr("android-local"); }
static char* core_locale() { return dup_cstr("en_US"); }
static char* core_lang() { return dup_cstr("en"); }
static char* core_country() { return dup_cstr("US"); }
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
static void gc_auth() {
  if (!g_img_base) return;
  // GameCenterPlatform$$AuthenticateCallbackWrapper at 0x169f148 in iOS 1.3.0
  using AuthCb = void (*)(int, void*, void*);
  reinterpret_cast<AuthCb>(g_img_base + 0x169F148)(1, nullptr, nullptr);
}
static void* gc_user_id() { return rt_il2cpp_string_new("local"); }
static void* gc_user_name() { return rt_il2cpp_string_new("Player"); }
static void gc_report_progress(void* id_str, double progress, void* cb) {
  char id[256];
  rt_il2cpp_string_to_utf8(id_str, id, sizeof(id));
  rt_log("gc_report_progress: %s = %.2f", id, progress);
  if (cb) {
    auto* p = static_cast<uint8_t*>(cb);
    using DelBool = void (*)(void*, uint8_t, void*);
    auto fn = *reinterpret_cast<DelBool*>(p + 0x10);
    if (fn) fn(*reinterpret_cast<void**>(p + 0x20), 1, *reinterpret_cast<void**>(p + 0x28));
  }
}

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
  add_fn(GC "GameCenterPlatform::Internal_UserID", reinterpret_cast<void*>(gc_user_id));
  add_fn(GC "GameCenterPlatform::Internal_UserName", reinterpret_cast<void*>(gc_user_name));
  add_fn(GC "GameCenterPlatform::ShowDefaultAchievementBanner", reinterpret_cast<void*>(noop_void));
  add_fn(GC "GcLeaderboard::GcLeaderboard_Dispose", reinterpret_cast<void*>(noop_void));
#undef GC
}

// -----------------------------------------------------------------------------
// Install all 81 plugin / direct-ObjC / FairPlay function pointers by original VA
// -----------------------------------------------------------------------------
static void* handler_for_va(uint64_t va) {
  switch (va) {
    // DeviceAccount / HLLogin / HLReportAchievement
    case 0xD15AC8: return reinterpret_cast<void*>(acct_id);
    case 0xD15C20: return reinterpret_cast<void*>(noop_void);       // HLLoginInitialise
    case 0xD16308: return reinterpret_cast<void*>(noop_void);       // HLRequestLogin
    case 0xD164A0: return reinterpret_cast<void*>(ret_one_i);       // HLIsLoggedIn
    case 0xD164B4: return reinterpret_cast<void*>(ret_zero_i);      // HLIsMultiplayerRestricted
    case 0xD164FC: return reinterpret_cast<void*>(ret_zero_i);      // HLIsLoginBusy
    case 0xD16508: return reinterpret_cast<void*>(ret_zero_i);      // HLIsUnderage
    case 0xD16550: return reinterpret_cast<void*>(acct_nick);       // HLGetAccountNickname
    case 0xD16604: return reinterpret_cast<void*>(noop_void);       // HLLoadAccountPlayerNames
    case 0xD168CC: return reinterpret_cast<void*>(ret_one_i);       // HLGetAchievementsLoaded
    case 0xD168D8: return reinterpret_cast<void*>(ret_zero_d);      // HLGetAchievementProgress
    case 0xD16AF0: return reinterpret_cast<void*>(acct_report_ach); // HLReportAchievement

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

    // FairPlay, Notifications, Share, HealthMonitor, OutputPlugin, AccessPoint -> safe no-ops
    default: return reinterpret_cast<void*>(noop_void);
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
