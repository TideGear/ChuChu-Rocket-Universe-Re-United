// Multiplayer without a separate server program (multiplayer.cpp). Every function may be called from the game's main thread.
#pragma once
#include <stdint.h>
#include <string>
enum class MpOnline { Off, Opening, Ready, Manual, Blocked, Failed };
uint16_t mp_start();                                          // start the network thread; the loopback port the game talks to, or 0
void mp_online(bool on);                                      // let invited friends connect over the internet
MpOnline mp_state();                                          // Manual: this router needs a port forwarded by hand. Blocked: the provider shares one address between customers
std::string mp_invite(const std::string& code);               // the invitation to the lobby with this code, or "" if there is no public address
std::string mp_accept(const std::string& text);               // find an invitation or a plain code in this text: the lobby code to enter, or ""
constexpr int kMpOnlinePort = 27891;
