// The local player profile that stands in for Game Center (rt_profile.cpp). Names follow the game's native functions.
#pragma once
#include <string>
#include <utility>
#include <vector>

char* dup_cstr(const char* s);                               // malloc'd: the game frees the strings it receives

char* acct_id();
char* acct_nick();
void acct_report_ach(const char* id, float progress);
void acct_load_names(const char* ids_csv);
std::string acct_take_names();                               // "id|name,id|name" once after acct_load_names()

double ach_get_progress(const char* raw_id);
std::vector<std::pair<const char*, double>> ach_progress();  // every achievement that has been started

void gc_auth();
void* gc_user_id();
void* gc_user_name();
void gc_report_progress(void* id_str, double progress, void* callback);
void gc_dashboard();
