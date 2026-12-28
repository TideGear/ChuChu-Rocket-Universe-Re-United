// Test builds only (-DCCR_TEST): feeds mouse, keyboard and pad input to the game from a text file, so that it can be driven without touching the real devices.
//   m x y | d | u | c x y (click) | r x y (right click) | k <KeyCode> (press) | kd/ku <KeyCode> | w n (wait n frames) | s dy (scroll) | pad <buttons hex> lx ly (held until the next pad line) | pads n (pretend n pads are connected) | ach <id> (report an achievement as done)
#include "rt.h"
#include <string_view>
#include <deque>
#include <vector>
#include <set>
#include <xinput.h>
int t_pads = -1; XINPUT_GAMEPAD t_pad;
bool test_pad_key(int k); bool test_pad_down(int k); bool test_pad_up(int k);
static HWND wnd(); void ach_report(const char* raw_id, double progress);
// Separate save directories for simultaneous scripted LAN clients.
static SV void* test_save_path() {
  using StringNew = SV void* (*)(const char*);
  return ((StringNew)img_export("_il2cpp_string_new"))(getenv("CCR_TEST_SAVE"));
}
static std::deque<std::string> q; static float mx = -1, my = -1, scroll; static bool btn[3], pbtn[3]; static std::set<int> keys, pkeys; static int wait_; static u64 frames;
void test_tick() {
  static const char* path = getenv("CCR_INPUT"); if (!path) return; static long pos; frames++;
  { static LARGE_INTEGER fq, t0, tl; static int n; static double worst; LARGE_INTEGER t; QueryPerformanceCounter(&t); if (!fq.QuadPart) { QueryPerformanceFrequency(&fq); t0 = tl = t; }
    double d = double(t.QuadPart - tl.QuadPart) / fq.QuadPart; tl = t; if (d > worst) worst = d; n++; double e = double(t.QuadPart - t0.QuadPart) / fq.QuadPart; if (e >= 3) { rt_log("fps %.1f worst frame %.1f ms", n / e, worst * 1000); n = 0; worst = 0; t0 = t; } } memcpy(pbtn, btn, sizeof btn); pkeys = keys; scroll = 0;
  if (FILE* f = fopen(path, "rb")) { fseek(f, 0, SEEK_END); if (ftell(f) < pos) pos = 0; fseek(f, pos, SEEK_SET); char b[256]; while (fgets(b, 256, f)) { if (!strchr(b, '\n')) break; pos = ftell(f); q.push_back(b); } fclose(f); }
  if (wait_ > 0) { wait_--; return; } if (q.empty()) return;
  std::string l = q.front(); q.pop_front(); char c[16] = ""; float a = 0, d = 0; int n = sscanf(l.c_str(), "%15s %f %f", c, &a, &d); std::string_view v = c; if (n < 1) return;
  auto then = [](std::initializer_list<std::string> x) { q.insert(q.begin(), x); }; char xy[64]; snprintf(xy, 64, "m %g %g", a, d);
  if (v == "text") { // TMP input fields consume window events, not GetKeyInt.
    for (char ch : l.substr(5)) if (ch >= ' ' && ch <= '~') PostMessageW(wnd(), WM_CHAR, ch, 1);
  } else if (v == "ach") { l.erase(l.find_last_not_of("\r\n ") + 1); ach_report(l.c_str() + 4, 100); }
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
