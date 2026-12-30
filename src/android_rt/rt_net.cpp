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

static JavaVM* g_jvm = nullptr;
static jclass g_act_cls = nullptr;

static JNIEnv* acquire_env(bool* did_attach) {
  *did_attach = false;
  if (!g_jvm || !g_act_cls) return nullptr;
  JNIEnv* env = nullptr;
  if (g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) {
    return env;
  }
  if (g_jvm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
    *did_attach = true;
    return env;
  }
  return nullptr;
}

bool rt_host_clipboard_get(char* out, size_t out_sz) {
  if (!out || out_sz == 0) return false;
  out[0] = '\0';
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return false;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "getClipboardText", "()Ljava/lang/String;");
  bool ok = false;
  if (mid) {
    jstring js = static_cast<jstring>(env->CallStaticObjectMethod(g_act_cls, mid));
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
    } else if (js) {
      const char* utf = env->GetStringUTFChars(js, nullptr);
      if (utf) {
        size_t n = strlen(utf);
        if (n >= out_sz) n = out_sz - 1;
        memcpy(out, utf, n);
        out[n] = '\0';
        env->ReleaseStringUTFChars(js, utf);
        ok = true;
      }
      env->DeleteLocalRef(js);
    }
  }
  if (attached) g_jvm->DetachCurrentThread();
  return ok;
}

bool rt_host_clipboard_set(const char* text, const char* toast) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return false;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "setClipboardText", "(Ljava/lang/String;Ljava/lang/String;)Z");
  jboolean ok = JNI_FALSE;
  if (mid) {
    jstring jt = env->NewStringUTF(text ? text : "");
    jstring jm = toast ? env->NewStringUTF(toast) : nullptr;
    ok = env->CallStaticBooleanMethod(g_act_cls, mid, jt, jm);
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
      ok = JNI_FALSE;
    }
    if (jt) env->DeleteLocalRef(jt);
    if (jm) env->DeleteLocalRef(jm);
  }
  if (attached) g_jvm->DetachCurrentThread();
  return ok == JNI_TRUE;
}

void rt_host_toast(const char* msg) {
  if (!msg || !*msg) return;
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "showToast", "(Ljava/lang/String;)V");
  if (mid) {
    jstring jm = env->NewStringUTF(msg);
    env->CallStaticVoidMethod(g_act_cls, mid, jm);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (jm) env->DeleteLocalRef(jm);
  }
  if (attached) g_jvm->DetachCurrentThread();
}

void rt_host_share_text(const char* text, const char* toast) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "shareText", "(Ljava/lang/String;Ljava/lang/String;)V");
  if (mid) {
    jstring jt = env->NewStringUTF(text ? text : "");
    jstring jm = toast ? env->NewStringUTF(toast) : nullptr;
    env->CallStaticVoidMethod(g_act_cls, mid, jt, jm);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (jt) env->DeleteLocalRef(jt);
    if (jm) env->DeleteLocalRef(jm);
  }
  if (attached) g_jvm->DetachCurrentThread();
}

void rt_host_prompt_invite(const char* current_text) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "promptOnlineInvite", "(Ljava/lang/String;)V");
  if (mid) {
    jstring jt = env->NewStringUTF(current_text ? current_text : "");
    env->CallStaticVoidMethod(g_act_cls, mid, jt);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (jt) env->DeleteLocalRef(jt);
  }
  if (attached) g_jvm->DetachCurrentThread();
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeSubmitOnlineInvite(
    JNIEnv* env, jclass, jstring text) {
  if (!text) return;
  const char* utf = env->GetStringUTFChars(text, nullptr);
  if (utf) {
    rt_mp_ui_submit_invite(utf);
    env->ReleaseStringUTFChars(text, utf);
  }
}

void rt_host_prompt_server(const char* current_server) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "promptDedicatedServer", "(Ljava/lang/String;)V");
  if (mid) {
    jstring jt = env->NewStringUTF(current_server ? current_server : "");
    env->CallStaticVoidMethod(g_act_cls, mid, jt);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (jt) env->DeleteLocalRef(jt);
  }
  if (attached) g_jvm->DetachCurrentThread();
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeSetDedicatedServer(
    JNIEnv* env, jclass, jstring addr) {
  if (!addr) {
    rt_mp_ui_set_server("");
    return;
  }
  const char* utf = env->GetStringUTFChars(addr, nullptr);
  if (utf) {
    rt_mp_ui_set_server(utf);
    env->ReleaseStringUTFChars(addr, utf);
  }
}

void rt_host_prompt_name(const char* current_name) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, "promptPlayerName", "(Ljava/lang/String;)V");
  if (mid) {
    jstring jt = env->NewStringUTF(current_name ? current_name : "");
    env->CallStaticVoidMethod(g_act_cls, mid, jt);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (jt) env->DeleteLocalRef(jt);
  }
  if (attached) g_jvm->DetachCurrentThread();
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeSetPlayerName(
    JNIEnv* env, jclass, jstring name) {
  if (!name) {
    rt_mp_ui_set_name("");
    return;
  }
  const char* utf = env->GetStringUTFChars(name, nullptr);
  if (utf) {
    rt_mp_ui_set_name(utf);
    env->ReleaseStringUTFChars(name, utf);
  }
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeInitReUnited(
    JNIEnv* env, jclass cls, jstring defs_path, jstring save_dir, jstring streaming_dir, jstring game_dir) {
  if (!g_jvm) env->GetJavaVM(&g_jvm);
  if (!g_act_cls && cls) g_act_cls = static_cast<jclass>(env->NewGlobalRef(cls));
  if (save_dir) {
    const char* sutf = env->GetStringUTFChars(save_dir, nullptr);
    if (sutf && *sutf) {
      rt_plugins_set_save_dir(sutf);
      mp_set_save_dir(sutf);
    }
    if (sutf) env->ReleaseStringUTFChars(save_dir, sutf);
  }
  if (streaming_dir) {
    const char* sautf = env->GetStringUTFChars(streaming_dir, nullptr);
    if (sautf && *sautf) rt_set_streaming_assets_dir(sautf);
    if (sautf) env->ReleaseStringUTFChars(streaming_dir, sautf);
  }
  if (game_dir) {
    const char* gutf = env->GetStringUTFChars(game_dir, nullptr);
    if (gutf && *gutf) rt_set_game_save_dir(gutf);
    if (gutf) env->ReleaseStringUTFChars(game_dir, gutf);
  }
  if (!defs_path) return;
  const char* utf = env->GetStringUTFChars(defs_path, nullptr);
  if (utf && *utf) {
    uint16_t port = mp_start_with_defs(utf, 27890);
    rt_log("net: embedded multiplayer server started on 127.0.0.1:%u", (unsigned)port);
  }
  if (utf) env->ReleaseStringUTFChars(defs_path, utf);
}

static bool call_activity(const char* name) {
  bool attached = false;
  JNIEnv* env = acquire_env(&attached);
  if (!env) return false;
  jmethodID mid = env->GetStaticMethodID(g_act_cls, name, "()V");
  if (mid) env->CallStaticVoidMethod(g_act_cls, mid);
  bool ok = mid && !env->ExceptionCheck();
  if (env->ExceptionCheck()) env->ExceptionClear();
  if (attached) g_jvm->DetachCurrentThread();
  return ok;
}
bool rt_intro_play() { return call_activity("playIntro"); }
void rt_intro_stop() { call_activity("stopIntro"); }

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeIntroFinished(JNIEnv*, jclass) {
  rt_intro_finished();
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeSetPadY(JNIEnv*, jclass, jfloat y) {
  rt_set_pad_y(y);
}

extern "C" __attribute__((visibility("default"))) JNIEXPORT void JNICALL
Java_com_unity3d_player_UnityPlayerActivity_nativeSetLocale(JNIEnv* env, jclass, jstring lang, jstring country) {
  const char* l = lang ? env->GetStringUTFChars(lang, nullptr) : nullptr;
  const char* c = country ? env->GetStringUTFChars(country, nullptr) : nullptr;
  rt_set_locale(l, c);
  if (l) env->ReleaseStringUTFChars(lang, l);
  if (c) env->ReleaseStringUTFChars(country, c);
}

const CcrSym g_net_syms[] = {
    {nullptr, nullptr},
};
