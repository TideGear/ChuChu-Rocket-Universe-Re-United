#pragma once
// Cross-platform C++ LAN client matching the Re-United / SEGA NetworkBuffer protocol.
// Uses Winsock on Windows and POSIX sockets on macOS, Linux, Android, and iOS.
#include <cstdint>

struct CcrLan;

struct CcrLanEvent {
    int32_t kind;         // 0=None, 1=Joined, 2=BattleLoad, 3=BattleStart, 4=Arrow, 5=BattleFinish, 6=BattleResult, 7=Error
    int32_t player_index;
    int32_t frame;
    int32_t node_id;
    int32_t exit_dir;
    int32_t param;
    char text[64];
};
static_assert(sizeof(CcrLanEvent) == 88);

#if defined(_WIN32)
#define CCR_LAN_API extern "C" __declspec(dllexport)
#else
#define CCR_LAN_API extern "C" __attribute__((visibility("default")))
#endif

CCR_LAN_API CcrLan* ccr_lan_create();
CCR_LAN_API void ccr_lan_destroy(CcrLan* lan);
CCR_LAN_API bool ccr_lan_create_lobby(CcrLan* lan, const char* host, uint16_t port);
CCR_LAN_API bool ccr_lan_join_lobby(CcrLan* lan, const char* host, uint16_t port, const char* code);
CCR_LAN_API bool ccr_lan_start_game(CcrLan* lan);
CCR_LAN_API bool ccr_lan_send_ready(CcrLan* lan);
CCR_LAN_API bool ccr_lan_send_arrow(CcrLan* lan, int32_t node_id, int32_t exit_dir);
CCR_LAN_API bool ccr_lan_send_scores(CcrLan* lan, const int32_t* teams, const int32_t* scores, uint32_t count);
CCR_LAN_API bool ccr_lan_poll(CcrLan* lan, CcrLanEvent* out_event);
