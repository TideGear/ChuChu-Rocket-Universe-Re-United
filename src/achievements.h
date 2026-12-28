// Achievement storage (achievements.cpp) and its in-game page and banner (achievements_ui.cpp).
#pragma once
#include <stdint.h>
#include <vector>
// title and desc are Hardlight.Enums.Strings. symbol is the constellation's sprite. Completing earns silver and perfecting gold.
struct AchRow { int32_t title, desc; bool unlocked; int64_t unlocked_at; const char* symbol; bool gold, lift_off; };
std::vector<AchRow> ach_rows();
void ach_ui_unlocked(const AchRow& row);                   // queue a banner
void ach_ui_open();                                        // Settings > Achievements was pressed
void ach_ui_tick(unsigned pad_buttons, float pad_y);       // once per frame on the game's main thread
void* find_il2cpp_class(const char* ns, const char* name);
