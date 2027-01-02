// Cross-platform lobby server (multiplayer.cpp). Every function may be called from the game's main thread.
#pragma once
#include <stdint.h>
#include <string>

enum class MpOnline { Off, Opening, Ready, Manual, Blocked, Failed };

struct MpServerConfig {
  std::string defs_path;
  std::string public_url;      // optional; inferred per-request from HTTP Host: header if empty
  uint16_t port = 27890;
  uint32_t max_rooms = 32;
  uint32_t max_clients = 128;
  uint32_t max_per_ip = 8;
  uint32_t round_seconds = 0;  // 0 = use game_definitions.bytes
  bool local_only = false;
  bool open_port = false;      // UPnP + NAT-PMP on dedicated server port
  bool lan_broadcast = true;   // answer UDP 27890 "CCR?" probes when not local_only
  bool quiet = false;
  uint32_t run_seconds = 0;    // 0 = run until mp_stop_dedicated()
};

uint16_t mp_start();                                                        // start in-process server (ephemeral loopback port)
uint16_t mp_start_with_defs(const char* defs_path, uint16_t gate_port = 0); // start in-process server with explicit definitions & loopback port
void mp_online(bool on);                                                    // let invited friends connect over the internet
MpOnline mp_state();                                                        // Manual: forward port by hand. Blocked: router behind CGNAT/private IP
std::string mp_invite(const std::string& code);                             // invitation token for this lobby, or "" if no public address
std::string mp_accept(const std::string& text);                             // parse an invitation or plain 4-letter code; returns lobby code or ""
void mp_play_level(const std::string& level);                               // battle to play instead of the map pack's, while this player is the only person in the lobby ("" = none)
bool mp_take_host_left();                                                   // true once when an active remote host drops unexpectedly
bool mp_take_incompatible();                                                // the lobby exists but the gameplay rules differ
void mp_set_save_dir(const std::string& dir);                               // set save dir & auto-load multiplayer_server.txt
bool mp_set_server(const std::string& addr);                                // set dedicated server host[:port] ("" = local LAN/P2P) & persist
std::string mp_get_server();                                                // current dedicated server host:port, or "" for local
bool mp_set_player_name(const std::string& name);                           // set custom display name ("" = default), filtered & persisted
std::string mp_get_player_name();                                           // current custom display name, or "" for default

int mp_run_dedicated(const MpServerConfig& cfg);                            // run standalone HTTP + WebSocket server until stopped
void mp_stop_dedicated();                                                   // signal-safe stop request for mp_run_dedicated()

constexpr int kMpOnlinePort = 27891;
