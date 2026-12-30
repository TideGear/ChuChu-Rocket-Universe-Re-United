// The local player profile that stands in for Game Center: display name, the 37 achievements and their file, and the
// functions the game calls for them. Shared by Android, iPhone/iPad and Mac.
#include "rt_profile.h"
#include "rt_android.h"
#include "../achievement_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// Game Center's sign-in callback, GameCenterPlatform.AuthenticateCallbackWrapper(int, string)
#ifdef __x86_64__
static constexpr uintptr_t kAuthCallback = 0x12D1530;   // Mac 1.2.1
#else
static constexpr uintptr_t kAuthCallback = 0x169F148;   // iOS 1.3.0
#endif

static void* (*g_orig_string_new)(const char*) = nullptr;

void* rt_il2cpp_string_new(const char* utf8) {
  if (!g_orig_string_new) {
    g_orig_string_new = reinterpret_cast<void* (*)(const char*)>(rt_img_export("_il2cpp_string_new"));
  }
  return g_orig_string_new ? g_orig_string_new(utf8 ? utf8 : "") : nullptr;
}

void rt_il2cpp_string_to_utf8(const void* str_obj, char* out, size_t out_sz) {
  if (!out || out_sz == 0) return;
  out[0] = '\0';
  if (!str_obj) return;
  const auto* p = static_cast<const uint8_t*>(str_obj);
  int32_t len = 0;
  memcpy(&len, p + 0x10, 4);
  if (len <= 0 || len > 4096) return;
  const auto* w = reinterpret_cast<const uint16_t*>(p + 0x14);
  size_t pos = 0;
  for (int32_t i = 0; i < len && pos + 4 < out_sz; ++i) {
    uint32_t cp = w[i];
    if (cp < 0x80) {
      out[pos++] = static_cast<char>(cp);
    } else if (cp < 0x800) {
      out[pos++] = static_cast<char>(0xC0 | (cp >> 6));
      out[pos++] = static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out[pos++] = static_cast<char>(0xE0 | (cp >> 12));
      out[pos++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out[pos++] = static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  out[pos] = '\0';
}

char* dup_cstr(const char* s) {
  size_t n = strlen(s ? s : "");
  char* p = static_cast<char*>(malloc(n + 1));
  if (p) memcpy(p, s ? s : "", n + 1);
  return p;
}

// -----------------------------------------------------------------------------
// Offline save dir, player display name, and 37-entry achievements.json
// -----------------------------------------------------------------------------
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
#if defined(__APPLE__) && defined(__x86_64__)
  if (const char* user = getenv("USER"); user && *user) {
    std::string n = sanitize_name(user);
    if (!n.empty()) return n;
  }
#endif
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
    ach_ui_unlocked(ach_row(idx, true, static_cast<int64_t>(time(nullptr))));
  }
}

std::vector<AchRow> ach_rows() {
  std::lock_guard<std::mutex> lk(g_ach_mu);
  ach_load_locked();
  std::vector<AchRow> rows;
  for (int i = 0; i < kCatalogCount; ++i) rows.push_back(ach_row(i, g_ach_state[i].unlocked, g_ach_state[i].unlocked_at));
  return rows;
}

double ach_get_progress(const char* raw_id) {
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

// Apple's Game Center overlay, opened by the pause menu's Game Center button. The list itself needs the Settings dialog.
void gc_dashboard() {
  int got = 0;
  auto rows = ach_rows();
  for (auto& r : rows) got += r.unlocked;
  std::string msg = "Achievements: " + std::to_string(got) + " / " + std::to_string(rows.size()) + ". See them all in Settings.";
  rt_host_toast(msg.c_str());
}

// -----------------------------------------------------------------------------
// DeviceAccount / HLLogin / HLReportAchievement (local profile, matches Windows)
// -----------------------------------------------------------------------------
char* acct_id() { return dup_cstr(("T:" + player_display_name()).c_str()); }
char* acct_nick() { return dup_cstr(player_display_name().c_str()); }
void acct_report_ach(const char* id, float progress) { ach_report(id, static_cast<double>(progress)); }

void gc_auth() {
  if (!g_img_base) return;
  {
    std::lock_guard<std::mutex> lk(g_ach_mu);
    ach_load_locked();
  }
  using AuthCb = void (*)(int, void*, void*);
  reinterpret_cast<AuthCb>(g_img_base + kAuthCallback)(1, nullptr, nullptr);
}
void* gc_user_id() { return rt_il2cpp_string_new(("T:" + player_display_name()).c_str()); }
void* gc_user_name() { return rt_il2cpp_string_new(player_display_name().c_str()); }
void gc_report_progress(void* id_str, double progress, void* cb) {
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

// The game asks for the display names of the players in a lobby. Their ids are "T:" + the name they chose.
// Unity delivers such answers as messages on a later frame, so rt_ach_tick() hands this one over.
static std::mutex g_names_mu;
static std::string g_names;

void acct_load_names(const char* ids_csv) {
  std::string out;
  for (const char* p = ids_csv ? ids_csv : ""; *p;) {
    const char* comma = strchr(p, ',');
    std::string id(p, comma ? static_cast<size_t>(comma - p) : strlen(p));
    if (!id.empty()) {
      std::string name = sanitize_name(id);
      if (!out.empty()) out += ',';
      out += id + '|' + (name.empty() ? "Player" : name);
    }
    if (!comma) break;
    p = comma + 1;
  }
  if (out.empty()) return;
  std::lock_guard<std::mutex> lk(g_names_mu);
  g_names = out;
}

std::string acct_take_names() {
  std::lock_guard<std::mutex> lk(g_names_mu);
  return std::exchange(g_names, {});
}

std::vector<std::pair<const char*, double>> ach_progress() {
  std::lock_guard<std::mutex> lk(g_ach_mu);
  ach_load_locked();
  std::vector<std::pair<const char*, double>> out;
  for (int i = 0; i < kCatalogCount; ++i)
    if (g_ach_state[i].progress > 0.0) out.push_back({kCatalog[i].raw_id, g_ach_state[i].progress});
  return out;
}
