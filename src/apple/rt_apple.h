// In-game menus and achievements for the native iPhone/iPad (1.3.0) and Mac (1.2.1) game (rt_apple.cpp).
#pragma once
#include <string>

std::string apple_save_dir();                               // where the game keeps its saves on iPhone; our own folder on a Mac
void apple_install(const std::string& save_dir, bool menus); // from a constructor, before the game's code runs. menus: LAN / ONLINE, SERVER, SET NAME
