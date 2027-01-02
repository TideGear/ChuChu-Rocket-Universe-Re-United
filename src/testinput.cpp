// Test builds only (-DCCR_TEST): feeds mouse, keyboard and pad input to the game from a text file, so that it can be driven without touching the real devices.
//   m x y | d | u | c x y (click) | r x y (right click) | k <KeyCode> (press) | kd/ku <KeyCode> | w n (wait n frames) | s dy (scroll) | pad <buttons hex> lx ly (held until the next pad line) | pads n (pretend n pads are connected) | ach <id> (report an achievement as done) | dump | rect <object name> | level <name> (play that level) | sweep <file> <first> <step>
#include "rt.h"
#include "game_ui.h"
#include <string_view>
#include <deque>
#include <vector>
#include <set>
#include <xinput.h>
int t_pads = -1; XINPUT_GAMEPAD t_pad;
bool test_pad_key(int k); bool test_pad_down(int k); bool test_pad_up(int k);
static HWND wnd(); void ach_report(const char* raw_id, double progress);
// "dump": what the running game shows, for runs without a picture: scenes, cameras, visible text and shaders the engine turned down
static void dump() {
  auto active = [](Obj c) { return unbox<u8>(call(go_of(c), "get_activeInHierarchy")) != 0; }; int bad = 0, all = 0;
  for (int i = 0, n = unbox<int>(scall("UnityEngine.SceneManagement", "SceneManager", "get_sceneCount")); i < n; i++) { Obj sc = scall("UnityEngine.SceneManagement", "SceneManager", "GetSceneAt", {&i}); if (sc) rt_log("dump scene %s", utf8(call(sc, "get_name")).c_str()); }
  each_loaded("UnityEngine", "Camera", [&](Obj c) { Obj t = call(c, "get_targetTexture"); rt_log("dump camera %s active=%d enabled=%d depth=%g mask=%x clear=%d target=%s", name_of(c).c_str(), active(c), unbox<u8>(call(c, "get_enabled")), unbox<float>(call(c, "get_depth")), unbox<int>(call(c, "get_cullingMask")), unbox<int>(call(c, "get_clearFlags")), alive(t) ? name_of(t).c_str() : "-"); return false; });
  each_loaded("TMPro", "TMP_Text", [&](Obj c) { if (active(c)) if (std::string t = utf8(call(c, "get_text")); !t.empty()) rt_log("dump text %s: %.120s", name_of(c).c_str(), t.c_str()); return false; });
  each_loaded("UnityEngine.Video", "VideoPlayer", [&](Obj c) { rt_log("dump video %s active=%d prepared=%d playing=%d frame=%lld of %llu", name_of(c).c_str(), active(c), unbox<u8>(call(c, "get_isPrepared")), unbox<u8>(call(c, "get_isPlaying")), (long long)unbox<i64>(call(c, "get_frame")), (unsigned long long)unbox<u64>(call(c, "get_frameCount"))); return false; });
  each_loaded("UnityEngine", "MonoBehaviour", [&](Obj c) { static auto cn = api<SV const char* (*)(void*)>("_il2cpp_class_get_name"); if (active(c)) rt_log("dump script %s on %s", cn(*(void**)c), name_of(c).c_str()); return false; });
  each_loaded("UnityEngine", "Shader", [&](Obj c) { all++; if (!unbox<u8>(call(c, "get_isSupported"))) { bad++; rt_log("dump shader not supported: %s", name_of(c).c_str()); } return false; });
  rt_log("dump done: %d shaders, %d not supported", all, bad);
}
// "rect <ancestor>": the centre, size and tilt of everything shown below that object, measured in the ancestor's own axes
static void rects(const std::string& top) {
  each_loaded("UnityEngine", "RectTransform", [&](Obj t) {
    Obj a = t; std::string path; for (; alive(a) && name_of(a) != top; a = call(a, "get_parent")) path = "/" + name_of(a) + path;
    if (!alive(a) || a == t || !unbox<u8>(call(go_of(t), "get_activeInHierarchy"))) return false;
    struct R { float x, y, w, h; } r = unbox<R>(call(t, "get_rect")); V3 v[3] = {{r.x + r.w / 2, r.y + r.h / 2, 0}, {r.x + r.w, r.y + r.h / 2, 0}, {r.x + r.w / 2, r.y + r.h, 0}};
    for (V3& p : v) { V3 w = unbox<V3>(call(t, "TransformPoint", {&p})); p = unbox<V3>(call(a, "InverseTransformPoint", {&w})); }
    rt_log("rect %s centre %.1f %.1f right %.1f %.1f top %.1f %.1f", path.c_str(), v[0].x, v[0].y, v[1].x - v[0].x, v[1].y - v[0].y, v[2].x - v[0].x, v[2].y - v[0].y); return false; });
}
// Separate save directories for simultaneous scripted LAN clients.
static SV void* test_save_path() {
  using StringNew = SV void* (*)(const char*);
  return ((StringNew)img_export("_il2cpp_string_new"))(getenv("CCR_TEST_SAVE"));
}
static std::deque<std::string> q; static float mx = -1, my = -1, scroll; static bool btn[3], pbtn[3]; static std::set<int> keys, pkeys; static int wait_; static u64 frames;
// "sweep <file> <first> <step>": plays every step-th level named in the file: load, press Start, run a while, leave. One log line each
static struct { std::vector<std::string> names; size_t at = 0, step = 1; int phase = 0, t = 0; } sw;
static void sweep_tick() {
  if (sw.at >= sw.names.size()) { if (!sw.names.empty()) { rt_log("sweep finished"); sw.names.clear(); } return; }
  Obj flow = nullptr; each_loaded("", "AppFlow", [&](Obj o) { flow = o; return true; }); if (!flow) return; int st = *(int*)(flow + 0x38); const char* n = sw.names[sw.at].c_str(); sw.t++;
  auto to = [](int p) { sw.phase = p; sw.t = 0; };
  if (sw.phase == 0) { if (st != 4) sw.t = 0; if (sw.t < 45) return; int node = 0; rt_log("sweep %d %s load", (int)sw.at, n); call(flow, "LoadGame", {str(n), &node}); to(1); }
  else if (sw.phase == 1) { if (st == 7) to(2); else if (sw.t > 1500) { rt_log("sweep %d %s STUCK in state %d", (int)sw.at, n, st); TerminateProcess(GetCurrentProcess(), 3); } }
  else if (sw.phase == 2) { if (sw.t == 150) rt_log("sweep %d %s shown", (int)sw.at, n); if (sw.t == 180) q.insert(q.end(), {"c 640 578", "w 30", "c 1190 358"}); if (sw.t == 420) { rt_log("sweep %d %s left", (int)sw.at, n); call(flow, "UnloadGame"); to(3); } }
  else if (sw.phase == 3) { if (st == 4) { sw.at += sw.step; to(0); } else if (sw.t == 600) call(flow, "UnloadGame"); else if (sw.t > 1500) { rt_log("sweep %d %s STUCK leaving, state %d", (int)sw.at, n, st); TerminateProcess(GetCurrentProcess(), 4); } }
}
void test_tick() {
  static const char* path = getenv("CCR_INPUT"); if (!path) return; static long pos; frames++;
  { static LARGE_INTEGER fq, t0, tl; static int n; static double worst; LARGE_INTEGER t; QueryPerformanceCounter(&t); if (!fq.QuadPart) { QueryPerformanceFrequency(&fq); t0 = tl = t; }
    double d = double(t.QuadPart - tl.QuadPart) / fq.QuadPart; tl = t; if (d > worst) worst = d; n++; double e = double(t.QuadPart - t0.QuadPart) / fq.QuadPart; if (e >= 3) { rt_log("fps %.1f worst frame %.1f ms", n / e, worst * 1000); n = 0; worst = 0; t0 = t; } } memcpy(pbtn, btn, sizeof btn); pkeys = keys; scroll = 0;
  if (FILE* f = fopen(path, "rb")) { fseek(f, 0, SEEK_END); if (ftell(f) < pos) pos = 0; fseek(f, pos, SEEK_SET); char b[256]; while (fgets(b, 256, f)) { if (!strchr(b, '\n')) break; pos = ftell(f); q.push_back(b); } fclose(f); }
  sweep_tick();
  if (wait_ > 0) { wait_--; return; } if (q.empty()) return;
  std::string l = q.front(); q.pop_front(); char c[16] = ""; float a = 0, d = 0; int n = sscanf(l.c_str(), "%15s %f %f", c, &a, &d); std::string_view v = c; if (n < 1) return;
  auto then = [](std::initializer_list<std::string> x) { q.insert(q.begin(), x); }; char xy[64]; snprintf(xy, 64, "m %g %g", a, d);
  if (v == "text") { // TMP input fields consume window events, not GetKeyInt.
    for (char ch : l.substr(5)) if (ch >= ' ' && ch <= '~') PostMessageW(wnd(), WM_CHAR, ch, 1);
  } else if (v == "ach") { l.erase(l.find_last_not_of("\r\n ") + 1); ach_report(l.c_str() + 4, 100); }
  else if (v == "dump") dump();
  else if (v == "level") { l.erase(l.find_last_not_of("\r\n ") + 1); each_loaded("", "AppFlow", [&](Obj o) { int node = 0; call(o, "LoadGame", {str(l.substr(6)), &node}); rt_log("level %s asked for", l.c_str() + 6); return true; }); }
  else if (v == "sweep") { char file[200]; int first = 0, step = 1; sscanf(l.c_str(), "%*s %199s %d %d", file, &first, &step); sw.names.clear(); if (FILE* f = fopen(file, "r")) { char b[200]; while (fscanf(f, "%199s", b) == 1) sw.names.push_back(b); fclose(f); } sw.at = first; sw.step = step; sw.phase = sw.t = 0; rt_log("sweep of %d levels", (int)sw.names.size()); }
  else if (v == "rect") { l.erase(l.find_last_not_of("\r\n ") + 1); rects(l.substr(5)); }
  else if (v == "m") mx = a, my = d; else if (v == "d") btn[0] = true; else if (v == "u") btn[0] = false; else if (v == "rd") btn[1] = true; else if (v == "ru") btn[1] = false;
  else if (v == "c") then({xy, "w 3", "d", "w 3", "u"}); else if (v == "r") then({xy, "w 3", "rd", "w 3", "ru"}); else if (v == "kd") keys.insert((int)a); else if (v == "ku") keys.erase((int)a);
  else if (v == "k") { std::string k = std::to_string((int)a); then({"kd " + k, "w 4", "ku " + k}); } else if (v == "w") wait_ = (int)a; else if (v == "s") scroll = a; else if (v == "pads") t_pads = (int)a;
  else if (v == "pad") { unsigned b = 0; int lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0; sscanf(l.c_str(), "%*s %x %d %d %d %d %d %d", &b, &lx, &ly, &rx, &ry, &lt, &rt); t_pad = {}; t_pad.wButtons = (WORD)b; t_pad.sThumbLX = (SHORT)lx; t_pad.sThumbLY = (SHORT)ly; t_pad.sThumbRX = (SHORT)rx; t_pad.sThumbRY = (SHORT)ry; t_pad.bLeftTrigger = (BYTE)lt; t_pad.bRightTrigger = (BYTE)rt; }
}
static HWND wnd() { static HWND h; if (!h) EnumWindows([](HWND w, LPARAM) -> BOOL { DWORD p; GetWindowThreadProcessId(w, &p); wchar_t c[64]; GetClassNameW(w, c, 64); if (p == GetCurrentProcessId() && !wcscmp(c, L"UnityWndClass")) { h = w; return FALSE; } return TRUE; }, 0); return h; }
static SV int mb(int b) { return b >= 0 && b < 3 && btn[b]; } static SV int mbd(int b) { return b >= 0 && b < 3 && btn[b] && !pbtn[b]; } static SV int mbu(int b) { return b >= 0 && b < 3 && !btn[b] && pbtn[b]; }
static SV int k(int c) { return (t_pads > 0 && c >= 330 && c < 430) ? test_pad_key(c) : (int)keys.count(c); }
static SV int kd(int c) { return (t_pads > 0 && c >= 330 && c < 430) ? test_pad_down(c) : (int)(keys.count(c) && !pkeys.count(c)); }
static SV int ku(int c) { return (t_pads > 0 && c >= 330 && c < 430) ? test_pad_up(c) : (int)(!keys.count(c) && pkeys.count(c)); }
static SV void mp(float* v) { RECT r = {}; GetClientRect(wnd(), &r); v[0] = mx; v[1] = r.bottom - my; v[2] = 0; } static SV void sd(float* v) { v[0] = 0; v[1] = scroll; }
void* test_icall(std::string_view n) {
  if (n == "UnityEngine.Application::get_persistentDataPath" && getenv("CCR_TEST_SAVE")) return (void*)test_save_path;
  if (!getenv("CCR_INPUT")) return nullptr; static const std::pair<const char*, void*> t[] = {{"GetMouseButton", (void*)mb}, {"GetMouseButtonDown", (void*)mbd}, {"GetMouseButtonUp", (void*)mbu}, {"GetKeyInt", (void*)k}, {"GetKeyDownInt", (void*)kd}, {"GetKeyUpInt", (void*)ku}, {"get_mousePosition_Injected", (void*)mp}, {"get_mouseScrollDelta_Injected", (void*)sd}};
  if (n.starts_with("UnityEngine.Input::")) for (auto& e : t) if (n.substr(19) == e.first) return e.second; return nullptr;
}
