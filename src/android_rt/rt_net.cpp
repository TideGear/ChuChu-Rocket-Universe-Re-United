#include "rt_android.h"
#include "../multiplayer.h"

#include <arpa/inet.h>
#include <errno.h>
#include <jni.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>

#include <string_view>

static bool is_gatekeeper(const char* node) {
  if (!node) return false;
  return strstr(node, "hardlightgames.com") != nullptr || strstr(node, "sega") != nullptr;
}

static bool is_aws_probe(const char* node) {
  if (!node) return false;
  std::string_view sv(node);
  return sv.rfind("ec2.", 0) == 0 && sv.size() > 14 && sv.substr(sv.size() - 14) == ".amazonaws.com";
}

int rt_net_getaddrinfo(const char* node, const char* service, const void* hints, void** res) {
  if (is_gatekeeper(node)) {
    rt_log("net: redirecting %s:%s -> 127.0.0.1:27890", node, service ? service : "");
    return getaddrinfo("127.0.0.1", "27890", static_cast<const struct addrinfo*>(hints),
                       reinterpret_cast<struct addrinfo**>(res));
  }
  if (is_aws_probe(node)) {
    return getaddrinfo("127.0.0.1", service, static_cast<const struct addrinfo*>(hints),
                       reinterpret_cast<struct addrinfo**>(res));
  }
  return getaddrinfo(node, service, static_cast<const struct addrinfo*>(hints),
                     reinterpret_cast<struct addrinfo**>(res));
}

int rt_net_connect(int fd, const void* linux_addr, uint32_t addrlen) {
  return connect(fd, static_cast<const struct sockaddr*>(linux_addr), addrlen);
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeInitReUnited(
    JNIEnv* env, jclass, jstring defs_path, jstring save_dir, jstring streaming_dir) {
  if (save_dir) {
    const char* sutf = env->GetStringUTFChars(save_dir, nullptr);
    if (sutf && *sutf) rt_plugins_set_save_dir(sutf);
    if (sutf) env->ReleaseStringUTFChars(save_dir, sutf);
  }
  if (streaming_dir) {
    const char* sautf = env->GetStringUTFChars(streaming_dir, nullptr);
    if (sautf && *sautf) rt_set_streaming_assets_dir(sautf);
    if (sautf) env->ReleaseStringUTFChars(streaming_dir, sautf);
  }
  if (!defs_path) return;
  const char* utf = env->GetStringUTFChars(defs_path, nullptr);
  if (utf && *utf) {
    uint16_t port = mp_start_with_defs(utf, 27890);
    rt_log("net: embedded multiplayer server started on 127.0.0.1:%u", (unsigned)port);
  }
  if (utf) env->ReleaseStringUTFChars(defs_path, utf);
}

const CcrSym g_net_syms[] = {
    {nullptr, nullptr},
};
