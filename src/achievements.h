// Achievement storage (achievements.cpp) and its in-game page and banner (achievements_ui.cpp).
#pragma once
#include <stdint.h>
#include <vector>
struct AchRow { int32_t title, desc; bool unlocked; int64_t unlocked_at; };   // title and desc are Hardlight.Enums.Strings
std::vector<AchRow> ach_rows();
void ach_ui_unlocked(int32_t title, int32_t desc);         // queue a banner
void ach_ui_open();                                        // Settings > Achievements was pressed
void ach_ui_tick(unsigned pad_buttons, float pad_y);       // once per frame on the game's main thread
void* find_il2cpp_class(const char* ns, const char* name);
