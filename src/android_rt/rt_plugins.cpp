#include "rt_android.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <algorithm>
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
// Offline save dir, player display name, and 37-entry achievements.json
// -----------------------------------------------------------------------------
struct AchDef {
  const char* key;
  const char* raw_id;
  const char* fallback_title;
};

static const AchDef kCatalog[] = {
  {"TUTORIAL_COMPLETE", "grp.arcadeFTUX.ACHIEVEMENT_TITLE_TUTORIAL_COMPLETE", "Lift Off!"},
  {"CONSTELLATION_COMPLETE_SPACE_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_1", "Chutorial Complete!"},
  {"CONSTELLATION_PERFECT_SPACE_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_1", "Smoushed It!"},
  {"CONSTELLATION_COMPLETE_SPACE_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_2", "Hardly Rocket Science"},
  {"CONSTELLATION_PERFECT_SPACE_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_2", "Blast Off!"},
  {"CONSTELLATION_COMPLETE_SPACE_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_3", "Cheesy Peasy"},
  {"CONSTELLATION_PERFECT_SPACE_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_3", "Cheesy Does It!"},
  {"CONSTELLATION_COMPLETE_FOOD_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_1", "Let them eat Cake"},
  {"CONSTELLATION_PERFECT_FOOD_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_1", "Have your cake and eat it."},
  {"CONSTELLATION_COMPLETE_FOOD_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_2", "Getting Fruity"},
  {"CONSTELLATION_PERFECT_FOOD_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_2", "How do you like them apples?"},
  {"CONSTELLATION_COMPLETE_FOOD_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_3", "Brain Freeze"},
  {"CONSTELLATION_PERFECT_FOOD_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_3", "Cream of the Crop"},
  {"CONSTELLATION_COMPLETE_BEACH_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_1", "Papa Don't Beach"},
  {"CONSTELLATION_PERFECT_BEACH_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_1", "Beachy Keen"},
  {"CONSTELLATION_COMPLETE_BEACH_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_2", "Drop in the Ocean"},
  {"CONSTELLATION_PERFECT_BEACH_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_2", "Down where it's wetter"},
  {"CONSTELLATION_COMPLETE_BEACH_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_3", "Shiver me timbers!"},
  {"CONSTELLATION_PERFECT_BEACH_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_3", "Climbing the Cor-pirate ladder"},
  {"CONSTELLATION_COMPLETE_RETRO_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_1", "Pinhead"},
  {"CONSTELLATION_PERFECT_RETRO_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_1", "Wizard"},
  {"CONSTELLATION_COMPLETE_RETRO_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_2", "Gone Phishing"},
  {"CONSTELLATION_PERFECT_RETRO_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_2", "Bio Digital Jazz, Man!"},
  {"CONSTELLATION_COMPLETE_RETRO_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_3", "Bit by Bit"},
  {"CONSTELLATION_PERFECT_RETRO_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_3", "Taking a Whole Byte"},
  {"CONSTELLATION_COMPLETE_MIXED_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_MIXED_1", "You win or you\xe2\x80\xa6"},
  {"CONSTELLATION_PERFECT_MIXED_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_MIXED_1", "Oh, I guess you won."},
  {"CONSTELLATION_COMPLETE_MIXED_3", "grp.ACHIEVEMENT_DESC_CONSTELLATION_COMPLETE_MIXED_3", "Royal Flush"},
  {"CONSTELLATION_PERFECT_MIXED_3", "grp.ACHIEVEMENT_DESC_CONSTELLATION_PERFECT_MIXED_3", "Receding Heir line"},
  {"CONSTELLATION_COMPLETE_MIXED_4", "grp.ACHIEVEMENT_DESC_CONSTELLATION_COMPLETE_MIXED_4", "The Cat's Meow"},
  {"CONSTELLATION_PERFECT_MIXED_4", "grp.ACHIEVEMENT_DESC_CONSTELLATION_PERFECT_MIXED_4", "The Cat's Pyjamas"},
  {"CONSTELLATION_COMPLETE_SPORTS_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_1", "You miss 100% of the shots you don\xe2\x80\x99t take."},
  {"CONSTELLATION_PERFECT_SPORTS_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_1", "If you can\xe2\x80\x99t outplay them, outwork them."},
  {"CONSTELLATION_COMPLETE_SPORTS_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_2", "Float like a Butterfly"},
  {"CONSTELLATION_PERFECT_SPORTS_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_2", "Sting like a Brie."},
  {"CONSTELLATION_COMPLETE_SPORTS_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_3", "They think it's all over\xe2\x80\xa6"},
  {"CONSTELLATION_PERFECT_SPORTS_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_3", "It is now!"},
};

static constexpr int kCatalogCount = static_cast<int>(sizeof(kCatalog) / sizeof(kCatalog[0]));

struct AchState {
  double progress = 0.0;
  bool unlocked = false;
  int64_t unlocked_at = 0;
};

static std::mutex g_ach_mu;
static std::string g_save_dir;
static AchState g_ach_state[kCatalogCount];
static bool g_ach_loaded = false;

static std::string sanitize_name(std::string s) {
  if (s.rfind("T:", 0) == 0) s.erase(0, 2);
  std::string out;
  for (unsigned char ch : s) {
    if (ch < 0x20 || ch == 0x7f || ch == ',' || ch == '|') continue;
    out.push_back(static_cast<char>(ch));
    if (out.size() >= 24) break;
  }
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

static std::string get_save_dir_locked() {
  std::string d = g_save_dir;
  while (!d.empty() && d.back() == '/') d.pop_back();
  return d;
}

static std::string player_display_name() {
  if (const char* env = getenv("CCR_PLAYER_NAME"); env && *env) {
    std::string n = sanitize_name(env);
    if (!n.empty()) return n;
  }
  std::string dir;
  {
    std::lock_guard<std::mutex> lk(g_ach_mu);
    dir = get_save_dir_locked();
  }
  if (!dir.empty()) {
    if (FILE* f = fopen((dir + "/player_name.txt").c_str(), "rb")) {
      char buf[128] = {};
      size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
      fclose(f);
      buf[nr] = '\0';
      std::string n = sanitize_name(buf);
      if (!n.empty()) return n;
    }
  }
  return "Player";
}

static int ach_find(const char* raw_id) {
  if (!raw_id || !*raw_id) return -1;
  std::string s = raw_id;
  if (size_t p = s.find("ACHIEVEMENT_TITLE_"); p != std::string::npos) s = s.substr(p + 18);
  else if (p = s.find("ACHIEVEMENT_DESC_"); p != std::string::npos) s = s.substr(p + 17);
  for (int i = 0; i < kCatalogCount; ++i) {
    if (strcasecmp(s.c_str(), kCatalog[i].key) == 0) return i;
  }
  return -1;
}

static void ach_load_locked() {
  if (g_ach_loaded) return;
  std::string dir = get_save_dir_locked();
  if (dir.empty()) return;
  g_ach_loaded = true;
  FILE* f = fopen((dir + "/achievements.json").c_str(), "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0 || sz > 2 * 1024 * 1024) {
    fclose(f);
    return;
  }
  std::string txt(static_cast<size_t>(sz), '\0');
  size_t rd = fread(txt.data(), 1, static_cast<size_t>(sz), f);
  fclose(f);
  txt.resize(rd);
  for (int i = 0; i < kCatalogCount; ++i) {
    std::string needle = std::string("\"") + kCatalog[i].key + "\"";
    size_t pos = txt.find(needle);
    if (pos == std::string::npos) continue;
    size_t ob = txt.find('{', pos + needle.size());
    size_t cb = ob == std::string::npos ? std::string::npos : txt.find('}', ob);
    if (ob == std::string::npos || cb == std::string::npos) continue;
    std::string block = txt.substr(ob, cb - ob + 1);
    auto find_num = [&](const char* field, double& out) -> bool {
      size_t p = block.find(field);
      if (p == std::string::npos) return false;
      p = block.find(':', p);
      if (p == std::string::npos) return false;
      char* end = nullptr;
      double v = strtod(block.c_str() + p + 1, &end);
      if (end == block.c_str() + p + 1) return false;
      out = v;
      return true;
    };
    double prog = 0.0, ts = 0.0;
    if (find_num("\"progress\"", prog)) g_ach_state[i].progress = std::clamp(prog, 0.0, 100.0);
    if (find_num("\"unlocked_at\"", ts)) g_ach_state[i].unlocked_at = static_cast<int64_t>(ts);
    if (g_ach_state[i].progress >= 99.999 || block.find("\"unlocked\": true") != std::string::npos) {
      g_ach_state[i].progress = 100.0;
      g_ach_state[i].unlocked = true;
    }
  }
}

static void ach_save_locked() {
  std::string dir = get_save_dir_locked();
  if (dir.empty()) return;
  std::string path = dir + "/achievements.json";
  std::string tmp = path + ".tmp";
  std::string out = "{\n  \"version\": 1,\n  \"achievements\": {\n";
  bool first = true;
  for (int i = 0; i < kCatalogCount; ++i) {
    if (g_ach_state[i].progress <= 0.0 && !g_ach_state[i].unlocked) continue;
    if (!first) out += ",\n";
    first = false;
    char buf[512];
    snprintf(buf, sizeof(buf),
             "    \"%s\": {\"id\": \"%s\", \"progress\": %.2f, \"unlocked\": %s, \"unlocked_at\": %lld}",
             kCatalog[i].key, kCatalog[i].raw_id, g_ach_state[i].progress,
             g_ach_state[i].unlocked ? "true" : "false", static_cast<long long>(g_ach_state[i].unlocked_at));
    out += buf;
  }
  out += "\n  }\n}\n";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return;
  fwrite(out.data(), 1, out.size(), f);
  fflush(f);
  fclose(f);
  rename(tmp.c_str(), path.c_str());
}

static void ach_report(const char* raw_id, double progress) {
  int idx = ach_find(raw_id);
  if (idx < 0) {
    rt_log("unknown achievement id: %s", raw_id ? raw_id : "(null)");
    return;
  }
  double clamped = std::clamp(progress, 0.0, 100.0);
  bool newly_unlocked = false;
  {
    std::lock_guard<std::mutex> lk(g_ach_mu);
    ach_load_locked();
    AchState& st = g_ach_state[idx];
    bool changed = false;
    if (clamped > st.progress + 1e-4) {
      st.progress = clamped;
      changed = true;
    }
    if (!st.unlocked && st.progress >= 99.999) {
      st.progress = 100.0;
      st.unlocked = true;
      st.unlocked_at = static_cast<int64_t>(time(nullptr));
      newly_unlocked = true;
      changed = true;
    }
    if (changed) ach_save_locked();
  }
  if (newly_unlocked) {
    rt_log("achievement unlocked: %s (%s)", kCatalog[idx].key, kCatalog[idx].fallback_title);
  }
}

static double ach_get_progress(const char* raw_id) {
  int idx = ach_find(raw_id);
  if (idx < 0) return 0.0;
  std::lock_guard<std::mutex> lk(g_ach_mu);
  ach_load_locked();
  return g_ach_state[idx].progress;
}

void rt_plugins_set_save_dir(const char* dir) {
  if (!dir || !*dir) return;
  std::lock_guard<std::mutex> lk(g_ach_mu);
  g_save_dir = dir;
  g_ach_loaded = false;
  ach_load_locked();
  rt_log("plugins: offline save dir set (%s)", g_save_dir.c_str());
}

// -----------------------------------------------------------------------------
// Generic safe no-ops
// -----------------------------------------------------------------------------
static void noop_void() {}
static int ret_zero_i() { return 0; }
static int ret_one_i() { return 1; }
static float ret_zero_f() { return 0.0f; }
static void* ret_null() { return nullptr; }

// -----------------------------------------------------------------------------
// DeviceAccount / HLLogin / HLReportAchievement (local profile, matches Windows)
// -----------------------------------------------------------------------------
static char* acct_id() { return dup_cstr(("T:" + player_display_name()).c_str()); }
static char* acct_nick() { return dup_cstr(player_display_name().c_str()); }
static void acct_report_ach(const char* id, float progress) { ach_report(id, static_cast<double>(progress)); }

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
  {
    std::lock_guard<std::mutex> lk(g_ach_mu);
    ach_load_locked();
  }
  // GameCenterPlatform$$AuthenticateCallbackWrapper at 0x169f148 in iOS 1.3.0
  using AuthCb = void (*)(int, void*, void*);
  reinterpret_cast<AuthCb>(g_img_base + 0x169F148)(1, nullptr, nullptr);
}
static void* gc_user_id() { return rt_il2cpp_string_new(("T:" + player_display_name()).c_str()); }
static void* gc_user_name() { return rt_il2cpp_string_new(player_display_name().c_str()); }
static void gc_report_progress(void* id_str, double progress, void* cb) {
  char id[256];
  rt_il2cpp_string_to_utf8(id_str, id, sizeof(id));
  ach_report(id, progress);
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
  add_fn("UnityEngine.iOS.Device::get_generation", reinterpret_cast<void*>(ret_zero_i));
}

// -----------------------------------------------------------------------------
// Install all 81 plugin / direct-ObjC / FairPlay function pointers by original VA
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
    case 0xD16604: return reinterpret_cast<void*>(noop_void);          // HLLoadAccountPlayerNames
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
