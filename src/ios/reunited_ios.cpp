// Native iOS (ARM64) companion framework for ChuChu Rocket! Universe Re-United.
// Keeps native iOS 1.3.0 Metal rendering, Unity 2020.3.12f1 player, and iOS touch controls intact.
#include <stdio.h>
#include <stdlib.h>

namespace {

__attribute__((constructor)) void reunited_ios_init() {
  const char* lan = getenv("CCR_LAN");
  fprintf(stderr, "[ReUnitediOS] Loaded native iOS companion framework (CCR_LAN=%s)\n",
          (lan && *lan) ? lan : "metadata default");
}

}  // namespace

extern "C" const char* ccr_ios_reunited_version() {
  return "Re-United iOS native companion 1.0";
}
