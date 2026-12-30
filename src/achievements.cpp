// Local achievement catalog and storage. The page and the unlock banner are in achievements_ui.cpp.
// Keeps all 37 built-in Apple Arcade achievements working offline in the active save directory
// (CCR_SAVE_DIR if set, otherwise %USERPROFILE%\AppData\LocalLow\SEGA\ChuChu Rocket! Universe\achievements.json).
#include "rt.h"
#include "achievement_catalog.h"
#include <shlobj.h>
#include <time.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct AchState {
  double progress = 0.0;
  bool unlocked = false;
  int64_t unlocked_at = 0;
};

static std::mutex g_mu;
static AchState g_state[kCatalogCount];
static bool g_loaded = false;

static std::wstring active_save_dir() {
  if (const wchar_t* env = _wgetenv(L"CCR_TEST_SAVE"); env && *env) return env;
  if (const wchar_t* env = _wgetenv(L"CCR_SAVE_DIR"); env && *env) return env;
  static const GUID kLocalAppDataLow = {0xA520A1A4, 0x1780, 0x4FF6, {0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16}};
  PWSTR p = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(kLocalAppDataLow, 0, nullptr, &p)) && p) {
    std::wstring d = std::wstring(p) + L"\\SEGA\\ChuChu Rocket! Universe";
    CoTaskMemFree(p);
    return d;
  }
  return L".";
}

static std::wstring achievements_file_path() {
  std::wstring dir = active_save_dir();
  while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
  return dir + L"\\achievements.json";
}

static int find_by_raw_or_key(const char* raw_id) {
  if (!raw_id || !*raw_id) return -1;
  std::string s = raw_id;
  // "grp." + an optional prefix set on the map node (the first level uses "arcadeFTUX.") + the string name.
  if (size_t p = s.find("ACHIEVEMENT_TITLE_"); p != std::string::npos) s = s.substr(p + 18);
  else if (p = s.find("ACHIEVEMENT_DESC_"); p != std::string::npos) s = s.substr(p + 17);
  for (int i = 0; i < kCatalogCount; ++i) {
    if (_stricmp(s.c_str(), kCatalog[i].key) == 0) return i;
  }
  return -1;
}

static void save_json_locked() {
  std::wstring dir = active_save_dir();
  SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  std::wstring path = achievements_file_path();
  std::wstring tmp = path + L".tmp";

  std::string out = "{\n  \"version\": 1,\n  \"achievements\": {\n";
  bool first = true;
  for (int i = 0; i < kCatalogCount; ++i) {
    if (g_state[i].progress <= 0.0 && !g_state[i].unlocked) continue;
    if (!first) out += ",\n";
    first = false;
    char buf[512];
    snprintf(buf, sizeof(buf),
             "    \"%s\": {\"id\": \"%s\", \"progress\": %.2f, \"unlocked\": %s, \"unlocked_at\": %lld}",
             kCatalog[i].key, kCatalog[i].raw_id, g_state[i].progress,
             g_state[i].unlocked ? "true" : "false", (long long)g_state[i].unlocked_at);
    out += buf;
  }
  out += "\n  }\n}\n";

  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(h, out.data(), (DWORD)out.size(), &written, nullptr);
  FlushFileBuffers(h);
  CloseHandle(h);
  MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

static void load_json_locked() {
  if (g_loaded) return;
  g_loaded = true;
  std::wstring path = achievements_file_path();
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD sz = GetFileSize(h, nullptr);
  if (sz == INVALID_FILE_SIZE || sz == 0 || sz > 2 * 1024 * 1024) { CloseHandle(h); return; }
  std::string txt(sz, '\0');
  DWORD rd = 0;
  ReadFile(h, txt.data(), sz, &rd, nullptr);
  CloseHandle(h);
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
    if (find_num("\"progress\"", prog)) {
      g_state[i].progress = std::clamp(prog, 0.0, 100.0);
    }
    if (find_num("\"unlocked_at\"", ts)) {
      g_state[i].unlocked_at = (int64_t)ts;
    }
    if (g_state[i].progress >= 99.999 || block.find("\"unlocked\": true") != std::string::npos) {
      g_state[i].progress = 100.0;
      g_state[i].unlocked = true;
    }
  }
}

static AchRow row_of(int i) { return ach_row(i, g_state[i].unlocked, g_state[i].unlocked_at); }

} // namespace

void ach_init_load() {
  std::lock_guard<std::mutex> l(g_mu);
  load_json_locked();
}

void ach_report(const char* raw_id, double progress) {
  int idx = find_by_raw_or_key(raw_id);
  if (idx < 0) { rt_log("unknown achievement id: %s", raw_id ? raw_id : "(null)"); return; }
  double clamped = std::clamp(progress, 0.0, 100.0);
  bool newly_unlocked = false;
  bool changed = false;
  {
    std::lock_guard<std::mutex> l(g_mu);
    load_json_locked();
    AchState& st = g_state[idx];
    if (clamped > st.progress + 1e-4) {
      st.progress = clamped;
      changed = true;
    }
    if (!st.unlocked && st.progress >= 99.999) {
      st.progress = 100.0;
      st.unlocked = true;
      st.unlocked_at = (int64_t)time(nullptr);
      newly_unlocked = true;
      changed = true;
    }
    if (changed) save_json_locked();
  }
  if (newly_unlocked) {
    rt_log("achievement unlocked: %s (%s)", kCatalog[idx].key, kCatalog[idx].fallback_title);
    ach_ui_unlocked(row_of(idx));
  }
}

std::vector<AchRow> ach_rows() {
  std::lock_guard<std::mutex> l(g_mu);
  load_json_locked();
  std::vector<AchRow> rows;
  for (int i = 0; i < kCatalogCount; ++i)
    rows.push_back(row_of(i));
  return rows;
}

void* find_il2cpp_class(const char* ns, const char* name) {
  using DomainGet = SV void* (*)();
  using DomainAsms = SV void** (*)(void*, size_t*);
  using AsmImg = SV void* (*)(void*);
  using ClsFromName = SV void* (*)(void*, const char*, const char*);
  auto domain_get = reinterpret_cast<DomainGet>(img_export("_il2cpp_domain_get"));
  auto domain_asms = reinterpret_cast<DomainAsms>(img_export("_il2cpp_domain_get_assemblies"));
  auto asm_img = reinterpret_cast<AsmImg>(img_export("_il2cpp_assembly_get_image"));
  auto cls_from = reinterpret_cast<ClsFromName>(img_export("_il2cpp_class_from_name"));
  if (!domain_get || !domain_asms || !asm_img || !cls_from) return nullptr;
  size_t count = 0;
  void** asms = domain_asms(domain_get(), &count);
  for (size_t i = 0; i < count; ++i) {
    if (void* img = asm_img(asms[i])) {
      if (void* cls = cls_from(img, ns, name)) return cls;
    }
  }
  return nullptr;
}

SV void* ach_build_gc_array() {
  using ArrNew = SV u8* (*)(void*, u64);
  using ObjNew = SV u8* (*)(void*);
  using StrNew = SV void* (*)(const char*);
  auto arr_new = reinterpret_cast<ArrNew>(img_export("_il2cpp_array_new"));
  auto obj_new = reinterpret_cast<ObjNew>(img_export("_il2cpp_object_new"));
  auto str_new = reinterpret_cast<StrNew>(img_export("_il2cpp_string_new"));

  static void* ach_cls = nullptr;
  if (!ach_cls) ach_cls = find_il2cpp_class("UnityEngine.SocialPlatforms.Impl", "Achievement");
  if (!ach_cls || !arr_new || !obj_new || !str_new) return nullptr;

  std::vector<std::pair<const char*, AchState>> entries;
  {
    std::lock_guard<std::mutex> l(g_mu);
    load_json_locked();
    for (int i = 0; i < kCatalogCount; ++i) {
      if (g_state[i].progress > 0.0 || g_state[i].unlocked) {
        entries.push_back({kCatalog[i].raw_id, g_state[i]});
      }
    }
  }
  u8* arr = arr_new(ach_cls, entries.size());
  if (!arr) return nullptr;
  for (size_t i = 0; i < entries.size(); ++i) {
    u8* obj = obj_new(ach_cls);
    if (!obj) continue;
    obj[0x10] = entries[i].second.unlocked ? 1 : 0; // m_Completed
    obj[0x11] = 0;                                   // m_Hidden
    *(void**)(obj + 0x20) = str_new(entries[i].first);
    *(double*)(obj + 0x28) = entries[i].second.progress;
    ((void**)(arr + 0x20))[i] = obj;
  }
  return arr;
}
