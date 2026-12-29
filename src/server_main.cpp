// Standalone cross-platform dedicated lobby/relay server for ChuChu Rocket! Universe Re-United.
// Works across Windows, Linux, macOS, Android, and iOS clients using the owner's game_definitions.bytes.
#include "multiplayer.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

static void on_signal(int) { mp_stop_dedicated(); }

static void usage(const char* argv0) {
  fprintf(
      stderr,
      "Usage: %s [options]\n"
      "  --defs <path>         Path to game_definitions.bytes (auto-checks ./ and work/game/)\n"
      "  --port <N>            TCP listen port (default: 27890)\n"
      "  --public-url <url>    Public host[:port] advertised to clients (default: HTTP Host header)\n"
      "  --max-rooms <N>       Max concurrent lobbies (default: 32)\n"
      "  --max-clients <N>     Max concurrent connections (default: 128)\n"
      "  --per-ip <N>          Max concurrent connections per IPv4 address (default: 8)\n"
      "  --seconds <N>         Override round length in seconds (default: from game definitions)\n"
      "  --run-seconds <N>     Stop automatically after N seconds (default: run until Ctrl+C)\n"
      "  --open-port           Attempt UPnP / NAT-PMP TCP port mapping on the router\n"
      "  --local-only          Bind 127.0.0.1 only (for local testing)\n"
      "  --no-lan-broadcast    Do not answer UDP 27890 LAN discovery probes\n"
      "  --quiet               Suppress routine log lines\n"
      "  -h, --help            Show this help\n",
      argv0);
}

static bool file_exists(const char* p) {
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  fclose(f);
  return true;
}

int main(int argc, char** argv) {
  MpServerConfig cfg;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto need = [&](const char* opt) -> const char* {
      if (i + 1 >= argc) {
        fprintf(stderr, "Missing value for %s\n", opt);
        exit(2);
      }
      return argv[++i];
    };
    if (a == "--defs") cfg.defs_path = need("--defs");
    else if (a == "--port") cfg.port = (uint16_t)atoi(need("--port"));
    else if (a == "--public-url") cfg.public_url = need("--public-url");
    else if (a == "--max-rooms") cfg.max_rooms = (uint32_t)strtoul(need("--max-rooms"), nullptr, 10);
    else if (a == "--max-clients") cfg.max_clients = (uint32_t)strtoul(need("--max-clients"), nullptr, 10);
    else if (a == "--per-ip") cfg.max_per_ip = (uint32_t)strtoul(need("--per-ip"), nullptr, 10);
    else if (a == "--seconds") cfg.round_seconds = (uint32_t)strtoul(need("--seconds"), nullptr, 10);
    else if (a == "--run-seconds") cfg.run_seconds = (uint32_t)strtoul(need("--run-seconds"), nullptr, 10);
    else if (a == "--open-port") cfg.open_port = true;
    else if (a == "--local-only") cfg.local_only = true;
    else if (a == "--no-lan-broadcast") cfg.lan_broadcast = false;
    else if (a == "--quiet") cfg.quiet = true;
    else if (a == "-h" || a == "--help") {
      usage(argv[0]);
      return 0;
    } else {
      fprintf(stderr, "Unknown option: %s\n", argv[i]);
      usage(argv[0]);
      return 2;
    }
  }

  if (cfg.defs_path.empty()) {
    const char* defaults[] = {
        "game_definitions.bytes",
        "work/game/ChuChu Rocket Universe_Data/StreamingAssets/Game Definitions/game_definitions.bytes",
    };
    for (const char* cand : defaults) {
      if (file_exists(cand)) {
        cfg.defs_path = cand;
        break;
      }
    }
  }
  if (cfg.defs_path.empty()) {
    fprintf(stderr, "Error: game_definitions.bytes not found. Pass --defs <path>.\n");
    usage(argv[0]);
    return 2;
  }

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  return mp_run_dedicated(cfg);
}
