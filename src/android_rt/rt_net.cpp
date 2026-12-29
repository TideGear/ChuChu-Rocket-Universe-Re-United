#include "rt_android.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>

// Redirects Sega Hardlight gatekeeper hostnames to local loopback (ready for embedded Re-United server in Stage 2B).
static bool is_gatekeeper(const char* node) {
  if (!node) return false;
  return strstr(node, "hardlightgames.com") != nullptr || strstr(node, "sega") != nullptr;
}

int rt_net_getaddrinfo(const char* node, const char* service, const void* hints, void** res) {
  if (is_gatekeeper(node)) {
    rt_log("net: redirecting %s:%s -> 127.0.0.1:27890", node, service ? service : "");
    return getaddrinfo("127.0.0.1", "27890", static_cast<const struct addrinfo*>(hints),
                       reinterpret_cast<struct addrinfo**>(res));
  }
  return getaddrinfo(node, service, static_cast<const struct addrinfo*>(hints),
                     reinterpret_cast<struct addrinfo**>(res));
}

int rt_net_connect(int fd, const void* linux_addr, uint32_t addrlen) {
  return connect(fd, static_cast<const struct sockaddr*>(linux_addr), addrlen);
}

const CcrSym g_net_syms[] = {
    {nullptr, nullptr},
};
