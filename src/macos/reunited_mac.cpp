// Native macOS (x86_64) companion dylib for ChuChu Rocket! Universe Re-United.
// Redirects regional AWS latency probes to loopback and supports CCR_LAN runtime
// override of the IL2CPP v24 global-metadata.dat gatekeeper literal via DYLD_INTERPOSE. Adds the in-game LAN / ONLINE,
// SERVER and SET NAME controls and the local achievements (../apple/rt_apple.cpp).
#include <mach-o/dyld.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include <string>
#include <string_view>

#include "../apple/rt_apple.h"
#include "../multiplayer.h"

#define DYLD_INTERPOSE(_replacement, _replacee)                                           \
  __attribute__((used)) static struct {                                                   \
    const void* replacement;                                                              \
    const void* replacee;                                                                 \
  } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = {             \
      (const void*)(unsigned long)&_replacement,                                          \
      (const void*)(unsigned long)&_replacee,                                             \
  };

namespace {

constexpr uint32_t kMetadataMagic = 0xFAB11BAF;
constexpr std::string_view kOrigGate = "https://gatekeeper.hardlightgames.com";
constexpr std::string_view kDefaultLocal = "http://127.0.0.1:27890";

std::string resolve_lan_url() {
  const char* env = getenv("CCR_LAN");
  if (!env || !*env) return {};
  std::string s(env);
  if (s.find("://") == std::string::npos) {
    s = "http://" + s;
  }
  const size_t host_start = s.find("://") + 3;
  if (s.find(':', host_start) == std::string::npos) {
    s += ":27890";
  }
  if (s.size() > kOrigGate.size()) {
    fprintf(stderr, "[ReUnitedMac] CCR_LAN URL exceeds %zu bytes, ignoring: %s\n", kOrigGate.size(), s.c_str());
    return {};
  }
  return s;
}

bool is_aws_probe(const char* node) {
  if (!node) return false;
  std::string_view sv(node);
  return sv.rfind("ec2.", 0) == 0 && sv.size() > 14 && sv.substr(sv.size() - 14) == ".amazonaws.com";
}

void maybe_patch_metadata(void* addr, size_t len, int prot) {
  if (!addr || addr == MAP_FAILED || len < 24) return;
  std::string url = resolve_lan_url();
  if (url.empty()) return;

  auto* hdr = static_cast<const uint32_t*>(addr);
  if (hdr[0] != kMetadataMagic || hdr[1] != 24) return;

  const size_t table = hdr[2];
  const size_t bytes = hdr[3];
  const size_t strings = hdr[4];
  const size_t length = hdr[5];
  if (table < 24 || (table % 4) != 0 || (bytes % 8) != 0) return;
  if (table > len || bytes > len - table || table + bytes > strings) return;
  if (strings > len || length > len - strings) return;

  auto* base = static_cast<char*>(addr);
  for (size_t pos = table; pos + 8 <= table + bytes; pos += 8) {
    auto* entry = reinterpret_cast<uint32_t*>(base + pos);
    const uint32_t slen = entry[0];
    const uint32_t soff = entry[1];
    if (soff > length || slen > length - soff) continue;
    char* text = base + strings + soff;
    std::string_view cur(text, slen);
    if (cur == kOrigGate || cur == kDefaultLocal) {
      const size_t slot = kOrigGate.size();
      if (soff + slot > length) continue;
      if ((prot & PROT_WRITE) == 0) {
        mprotect(addr, len, prot | PROT_WRITE);
      }
      memset(text, 0, slot);
      memcpy(text, url.data(), url.size());
      entry[0] = static_cast<uint32_t>(url.size());
      if ((prot & PROT_WRITE) == 0) {
        mprotect(addr, len, prot);
      }
      fprintf(stderr, "[ReUnitedMac] Redirected metadata gatekeeper -> %s\n", url.c_str());
      return;
    }
  }
}

int hooked_getaddrinfo(const char* node, const char* service, const struct addrinfo* hints, struct addrinfo** res) {
  if (is_aws_probe(node)) {
    return getaddrinfo("127.0.0.1", service, hints, res);
  }
  return getaddrinfo(node, service, hints, res);
}

void* hooked_mmap(void* addr, size_t len, int prot, int flags, int fd, off_t offset) {
  void* ptr = mmap(addr, len, prot, flags, fd, offset);
  if (ptr != MAP_FAILED && fd >= 0 && (flags & MAP_PRIVATE) != 0 && (prot & PROT_READ) != 0 && len >= 0x10000) {
    maybe_patch_metadata(ptr, len, prot);
  }
  return ptr;
}

DYLD_INTERPOSE(hooked_getaddrinfo, getaddrinfo)
DYLD_INTERPOSE(hooked_mmap, mmap)

std::string find_defs_path() {
  uint32_t sz = 0;
  _NSGetExecutablePath(nullptr, &sz);
  std::string exe(sz, '\0');
  if (_NSGetExecutablePath(exe.data(), &sz) != 0) return {};
  exe.resize(strlen(exe.c_str()));
  size_t s = exe.rfind('/');
  if (s == std::string::npos) return {};
  std::string macos_dir = exe.substr(0, s);
  size_t p = macos_dir.rfind('/');
  if (p == std::string::npos) return {};
  return macos_dir.substr(0, p) + "/Resources/Data/StreamingAssets/Game Definitions/game_definitions.bytes";
}

__attribute__((constructor)) void reunited_mac_init() {
  std::string lan = resolve_lan_url();
  std::string saves = apple_save_dir();
  apple_install(saves, lan.empty());
  mp_set_save_dir(saves);
  if (lan.empty()) {
    std::string defs = find_defs_path();
    if (!defs.empty()) {
      uint16_t port = mp_start_with_defs(defs.c_str(), 27890);
      fprintf(stderr, "[ReUnitedMac] Embedded multiplayer server started on 127.0.0.1:%u\n", (unsigned)port);
      if (const char* inv = getenv("CCR_INVITE"); inv && *inv) {
        std::string code = mp_accept(inv);
        fprintf(stderr, "[ReUnitedMac] CCR_INVITE %s\n", code.empty() ? "invalid" : ("accepted: " + code).c_str());
      }
    }
  }
  fprintf(stderr, "[ReUnitedMac] Loaded native macOS companion dylib (CCR_LAN=%s)\n",
          lan.empty() ? "embedded 127.0.0.1:27890" : lan.c_str());
}

}  // namespace

extern "C" const char* ccr_mac_reunited_version() {
  return "Re-United macOS native companion 1.0";
}
