// Native iOS (ARM64) companion framework for ChuChu Rocket! Universe Re-United.
// Keeps native iOS 1.3.0 Metal rendering, Unity 2020.3.12f1 player, and iOS touch controls intact,
// starts the embedded Re-United LAN server on 127.0.0.1:27890 unless CCR_LAN overrides it, and adds the in-game
// LAN / ONLINE, SERVER and SET NAME controls and the local achievements (../apple/rt_apple.cpp).
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "../apple/rt_apple.h"
#include "../multiplayer.h"

namespace {

std::string find_defs_path() {
  uint32_t sz = 0;
  _NSGetExecutablePath(nullptr, &sz);
  std::string exe(sz, '\0');
  if (_NSGetExecutablePath(exe.data(), &sz) != 0) return {};
  exe.resize(strlen(exe.c_str()));
  size_t s = exe.rfind('/');
  if (s == std::string::npos) return {};
  return exe.substr(0, s) + "/Data/Raw/Game Definitions/game_definitions.bytes";
}

__attribute__((constructor)) void reunited_ios_init() {
  const char* lan = getenv("CCR_LAN");
  std::string saves = apple_save_dir();
  apple_install(saves, !lan || !*lan);
  mp_set_save_dir(saves);
  if (!lan || !*lan) {
    std::string defs = find_defs_path();
    if (!defs.empty()) {
      uint16_t port = mp_start_with_defs(defs.c_str(), 27890);
      fprintf(stderr, "[ReUnitediOS] Embedded multiplayer server started on 127.0.0.1:%u\n", (unsigned)port);
      if (const char* inv = getenv("CCR_INVITE"); inv && *inv) {
        std::string code = mp_accept(inv);
        fprintf(stderr, "[ReUnitediOS] CCR_INVITE %s\n", code.empty() ? "invalid" : ("accepted: " + code).c_str());
      }
    }
  }
  fprintf(stderr, "[ReUnitediOS] Loaded native iOS companion framework (CCR_LAN=%s)\n",
          (lan && *lan) ? lan : "embedded 127.0.0.1:27890");
}

}  // namespace

extern "C" const char* ccr_ios_reunited_version() {
  return "Re-United iOS native companion 1.0";
}
