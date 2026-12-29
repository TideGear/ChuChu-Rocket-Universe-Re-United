// Android JNI + ANativeWindow bridge for the portable C++ runtime.
#ifdef __ANDROID__
#include "board.h"
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace {
struct AndroidSession {
    std::mutex mu;
    std::vector<uint8_t> board;
    CcrSim* sim = nullptr;
    CcrInput* input = nullptr;
    int view_w = 1280, view_h = 720;
    int render_w = 960, render_h = 540;
    float dpi = 320.0f;
    std::vector<uint32_t> frame_buf;

    void recompute_render_size() {
        int vw = std::max(1, view_w);
        int vh = std::max(1, view_h);
        int long_edge = std::max(vw, vh);
        if (long_edge > 960) {
            float scale = 960.0f / float(long_edge);
            render_w = std::max(1, int(vw * scale));
            render_h = std::max(1, int(vh * scale));
        } else {
            render_w = vw;
            render_h = vh;
        }
        if (input) {
            float scaled_dpi = dpi * (float(render_w) / float(vw));
            ccr_input_resize(input, float(render_w), float(render_h), scaled_dpi);
        }
    }
};

AndroidSession* to_sess(jlong h) { return reinterpret_cast<AndroidSession*>(h); }

jintArray make_status_array(JNIEnv* env, const SimStatus& st) {
    jint arr[6] = {jint(st.tick), jint(st.active_units), jint(st.rescued_chuchus),
                   jint(st.dead_chuchus), jint(st.arrows_placed), jint(st.outcome)};
    jintArray out = env->NewIntArray(6);
    if (out) env->SetIntArrayRegion(out, 0, 6, arr);
    return out;
}
} // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_reunited_ccr_NativeBridge_nativeCreate(
    JNIEnv*, jclass, jint w, jint h, jfloat dpi) {
    auto* s = new AndroidSession();
    s->view_w = std::max(1, int(w));
    s->view_h = std::max(1, int(h));
    s->dpi = (dpi > 10.0f) ? dpi : 320.0f;
    s->input = ccr_input_create(float(s->view_w), float(s->view_h), s->dpi);
    s->recompute_render_size();
    return reinterpret_cast<jlong>(s);
}

JNIEXPORT void JNICALL Java_com_reunited_ccr_NativeBridge_nativeDestroy(
    JNIEnv*, jclass, jlong handle) {
    auto* s = to_sess(handle);
    if (!s) return;
    if (s->sim) ccr_sim_destroy(s->sim);
    if (s->input) ccr_input_destroy(s->input);
    delete s;
}

JNIEXPORT void JNICALL Java_com_reunited_ccr_NativeBridge_nativeResize(
    JNIEnv*, jclass, jlong handle, jint w, jint h, jfloat dpi) {
    auto* s = to_sess(handle);
    if (!s) return;
    std::lock_guard<std::mutex> lock(s->mu);
    s->view_w = std::max(1, int(w));
    s->view_h = std::max(1, int(h));
    if (dpi > 10.0f) s->dpi = dpi;
    s->recompute_render_size();
}

JNIEXPORT jboolean JNICALL Java_com_reunited_ccr_NativeBridge_nativeLoadBoard(
    JNIEnv* env, jclass, jlong handle, jbyteArray data) {
    auto* s = to_sess(handle);
    if (!s || !data) return JNI_FALSE;
    jsize len = env->GetArrayLength(data);
    if (len <= 0) return JNI_FALSE;
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    env->GetByteArrayRegion(data, 0, len, reinterpret_cast<jbyte*>(buf.data()));
    CcrSim* fresh = ccr_sim_create(buf.data(), buf.size());
    if (!fresh) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(s->mu);
    if (s->sim) ccr_sim_destroy(s->sim);
    s->sim = fresh;
    s->board = std::move(buf);
    ccr_input_reset(s->input);
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_reunited_ccr_NativeBridge_nativeReset(
    JNIEnv*, jclass, jlong handle, jboolean clear_arrows) {
    auto* s = to_sess(handle);
    if (!s) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(s->mu);
    if (!s->sim || s->board.empty()) return JNI_FALSE;
    return ccr_sim_reset(s->sim, s->board.data(), s->board.size(), clear_arrows == JNI_TRUE) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL Java_com_reunited_ccr_NativeBridge_nativeTouch(
    JNIEnv* env, jclass, jlong handle, jintArray ids, jfloatArray xs, jfloatArray ys,
    jintArray phases, jfloatArray pressures, jint count, jfloat dt) {
    auto* s = to_sess(handle);
    if (!s || !s->input) return 0;
    std::vector<CcrTouchPoint> pts;
    if (count > 0 && ids && xs && ys && phases && pressures) {
        int n = std::min(int(count), 16);
        pts.resize(size_t(n));
        jint id_b[16]{}, ph_b[16]{};
        jfloat x_b[16]{}, y_b[16]{}, pr_b[16]{};
        env->GetIntArrayRegion(ids, 0, n, id_b);
        env->GetFloatArrayRegion(xs, 0, n, x_b);
        env->GetFloatArrayRegion(ys, 0, n, y_b);
        env->GetIntArrayRegion(phases, 0, n, ph_b);
        env->GetFloatArrayRegion(pressures, 0, n, pr_b);
        std::lock_guard<std::mutex> lock(s->mu);
        float sx = float(s->render_w) / float(std::max(1, s->view_w));
        float sy = float(s->render_h) / float(std::max(1, s->view_h));
        for (int i = 0; i < n; ++i) {
            pts[size_t(i)] = {id_b[i], x_b[i] * sx, y_b[i] * sy, ph_b[i], pr_b[i]};
        }
        CcrInputAction act{};
        const void* bptr = s->board.empty() ? nullptr : s->board.data();
        ccr_input_touch(s->input, bptr, s->board.size(), pts.data(), uint32_t(n), dt, &act);
        if (s->sim) {
            if (act.kind == 1) ccr_sim_place_arrow(s->sim, act.node_id, act.exit_dir);
            else if (act.kind == 2) ccr_sim_remove_arrow(s->sim, act.node_id);
        }
        return act.kind;
    }
    std::lock_guard<std::mutex> lock(s->mu);
    CcrInputAction act{};
    const void* bptr = s->board.empty() ? nullptr : s->board.data();
    ccr_input_touch(s->input, bptr, s->board.size(), nullptr, 0, dt, &act);
    return act.kind;
}

JNIEXPORT jint JNICALL Java_com_reunited_ccr_NativeBridge_nativeBack(
    JNIEnv*, jclass, jlong handle) {
    auto* s = to_sess(handle);
    if (!s || !s->input) return 3;
    std::lock_guard<std::mutex> lock(s->mu);
    CcrInputAction act{};
    ccr_input_back(s->input, &act);
    return act.kind;
}

JNIEXPORT jintArray JNICALL Java_com_reunited_ccr_NativeBridge_nativeStep(
    JNIEnv* env, jclass, jlong handle, jint turns) {
    auto* s = to_sess(handle);
    if (!s) return nullptr;
    SimStatus st{};
    {
        std::lock_guard<std::mutex> lock(s->mu);
        if (!s->sim) return nullptr;
        if (turns > 0) ccr_sim_step(s->sim, uint32_t(turns));
        ccr_sim_status(s->sim, &st);
    }
    return make_status_array(env, st);
}

JNIEXPORT jintArray JNICALL Java_com_reunited_ccr_NativeBridge_nativeStatus(
    JNIEnv* env, jclass, jlong handle) {
    auto* s = to_sess(handle);
    if (!s) return nullptr;
    SimStatus st{};
    {
        std::lock_guard<std::mutex> lock(s->mu);
        if (!s->sim) return nullptr;
        ccr_sim_status(s->sim, &st);
    }
    return make_status_array(env, st);
}

JNIEXPORT jint JNICALL Java_com_reunited_ccr_NativeBridge_nativeConsumeEvents(
    JNIEnv*, jclass, jlong handle) {
    auto* s = to_sess(handle);
    if (!s) return 0;
    std::lock_guard<std::mutex> lock(s->mu);
    return s->sim ? jint(ccr_sim_consume_events(s->sim)) : 0;
}

JNIEXPORT jint JNICALL Java_com_reunited_ccr_NativeBridge_nativeSynthPcm(
    JNIEnv* env, jclass, jint event_mask, jshortArray out, jint sample_rate) {
    if (!out || event_mask == 0) return 0;
    jsize max_frames = env->GetArrayLength(out);
    if (max_frames <= 0) return 0;
    std::vector<int16_t> pcm(static_cast<size_t>(max_frames));
    uint32_t n = ccr_audio_synth(uint32_t(event_mask), pcm.data(), uint32_t(max_frames), uint32_t(sample_rate));
    if (n > 0) env->SetShortArrayRegion(out, 0, jsize(n), pcm.data());
    return jint(n);
}

JNIEXPORT jintArray JNICALL Java_com_reunited_ccr_NativeBridge_nativeExtraStatus(
    JNIEnv* env, jclass, jlong handle) {
    auto* s = to_sess(handle);
    if (!s) return nullptr;
    SimExtraStatus ex{};
    {
        std::lock_guard<std::mutex> lock(s->mu);
        if (!s->sim) return nullptr;
        ccr_sim_extra_status(s->sim, &ex);
    }
    jint arr[7] = {jint(ex.mode), jint(ex.stars), jint(ex.bonuses_collected), jint(ex.bonuses_total),
                   jint(ex.keys_collected), jint(ex.arrow_budget), jint(ex.battle_score)};
    jintArray out = env->NewIntArray(7);
    if (out) env->SetIntArrayRegion(out, 0, 7, arr);
    return out;
}

JNIEXPORT jboolean JNICALL Java_com_reunited_ccr_NativeBridge_nativeRenderToSurfaceEx(
    JNIEnv* env, jclass, jlong handle, jobject surface, jfloat interp) {
    auto* s = to_sess(handle);
    if (!s || !surface) return JNI_FALSE;
    ANativeWindow* win = ANativeWindow_fromSurface(env, surface);
    if (!win) return JNI_FALSE;

    int rw = 0, rh = 0;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(s->mu);
        if (!s->sim || s->board.empty()) {
            ANativeWindow_release(win);
            return JNI_FALSE;
        }
        rw = s->render_w;
        rh = s->render_h;
        if (s->frame_buf.size() != size_t(rw) * size_t(rh))
            s->frame_buf.resize(size_t(rw) * size_t(rh));
        CcrInputState st{};
        ccr_input_state(s->input, &st);
        ok = ccr_sim_render_ex(s->sim, s->board.data(), s->board.size(), s->frame_buf.data(),
                               uint32_t(rw), uint32_t(rh), st.yaw, st.pitch, st.zoom,
                               st.selected_tile, st.preview_dir, float(interp));
    }
    if (ok && ANativeWindow_setBuffersGeometry(win, rw, rh, WINDOW_FORMAT_RGBA_8888) == 0) {
        ANativeWindow_Buffer buf{};
        if (ANativeWindow_lock(win, &buf, nullptr) == 0) {
            int copy_w = std::min(rw, buf.width);
            int copy_h = std::min(rh, buf.height);
            auto* dst = static_cast<uint32_t*>(buf.bits);
            for (int y = 0; y < copy_h; ++y) {
                std::memcpy(dst + size_t(y) * size_t(buf.stride),
                            s->frame_buf.data() + size_t(y) * size_t(rw),
                            size_t(copy_w) * sizeof(uint32_t));
            }
            ANativeWindow_unlockAndPost(win);
        } else {
            ok = false;
        }
    } else {
        ok = false;
    }
    ANativeWindow_release(win);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_reunited_ccr_NativeBridge_nativeRenderToSurface(
    JNIEnv* env, jclass cls, jlong handle, jobject surface) {
    return Java_com_reunited_ccr_NativeBridge_nativeRenderToSurfaceEx(env, cls, handle, surface, 1.0f);
}

} // extern "C"
#endif
