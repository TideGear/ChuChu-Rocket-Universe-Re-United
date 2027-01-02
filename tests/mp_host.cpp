// Runs src/multiplayer.cpp without the game: commands on stdin, answers and the log on stdout. Built and driven by tests/test_multiplayer.py.
#include "../src/multiplayer.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
void rt_log(const char* f, ...) { va_list a; va_start(a, f); printf("log "); vprintf(f, a); puts(""); va_end(a); }
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0); printf("port %d\n", mp_start()); char b[1024];
  while (fgets(b, sizeof b, stdin)) {
    b[strcspn(b, "\r\n")] = 0; std::string s = b;
    if (s == "online") mp_online(true); else if (s == "offline") mp_online(false); else if (s == "state") printf("state %d\n", (int)mp_state());
    else if (s == "host_left") printf("host_left %d\n", mp_take_host_left() ? 1 : 0);
    else if (s == "incompatible") printf("incompatible %d\n", mp_take_incompatible() ? 1 : 0);
    else if (s.rfind("dir ", 0) == 0) { mp_set_save_dir(s.substr(4)); printf("saved %s|%s\n", mp_get_player_name().c_str(), mp_get_server().c_str()); }
    else if (s.rfind("name ", 0) == 0) printf("name %d\n", mp_set_player_name(s.substr(5)) ? 1 : 0); else if (s.rfind("server ", 0) == 0) printf("server %d\n", mp_set_server(s.substr(7)) ? 1 : 0);
    else if (s.rfind("invite ", 0) == 0) printf("invite %s\n", mp_invite(s.substr(7)).c_str()); else if (s.rfind("accept ", 0) == 0) printf("accept %s\n", mp_accept(s.substr(7)).c_str());
  }
}
