// Portable iOS-style multi-touch gesture and desktop camera/input controller.
// Zero OS-specific headers; compiled identically into host tests/tools and Android ARM64.
#include "board.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265358979323846f;
// Tuning constants extracted from iOS 1.3.0 / Mac 1.2.1 common_scenes bundles:
constexpr float kAngleMultiplierDeg = 80.0f;
constexpr float kFalloffTime = 1.0f;
constexpr float kZoomSensitivity = 1.0f;
constexpr float kSwipeMinMM = 4.0f;
constexpr float kTapSlopMM = 2.5f;
constexpr float kDefaultDpi = 160.0f;
constexpr float kMinZoom = 0.25f;
constexpr float kMaxZoom = 4.0f;
constexpr float kMaxPitch = 1.48f; // ~85 deg

inline float wrap_yaw(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}
inline float clamp_pitch(float p) { return std::clamp(p, -kMaxPitch, kMaxPitch); }
inline float clamp_zoom(float z) { return std::clamp(z, kMinZoom, kMaxZoom); }
inline float safe_dt(float dt) { return (std::isfinite(dt) && dt > 0.0f) ? std::min(dt, 0.25f) : (1.0f / 60.0f); }
} // namespace

struct CcrInput {
    float width = 640.0f, height = 480.0f, dpi = kDefaultDpi;
    float yaw = 0.0f, pitch = 0.0f, zoom = 1.0f;
    float yaw_vel = 0.0f, pitch_vel = 0.0f;

    bool swiping_tile = false;
    bool dragging_camera = false;
    bool two_finger_active = false;
    int32_t primary_id = -1;
    int32_t selected_tile = -1;
    int32_t preview_dir = -1;

    float start_x = 0.0f, start_y = 0.0f;
    float prev_x = 0.0f, prev_y = 0.0f;
    float prev_mid_x = 0.0f, prev_mid_y = 0.0f;
    float prev_dist = 0.0f;

    float swipe_px() const {
        float d = (dpi > 10.0f && std::isfinite(dpi)) ? dpi : kDefaultDpi;
        return std::max(6.0f, kSwipeMinMM * (d / 25.4f));
    }
    float tap_slop_px() const {
        float d = (dpi > 10.0f && std::isfinite(dpi)) ? dpi : kDefaultDpi;
        return std::max(4.0f, kTapSlopMM * (d / 25.4f));
    }
    void cancel_gestures() {
        swiping_tile = false;
        dragging_camera = false;
        two_finger_active = false;
        primary_id = -1;
        selected_tile = -1;
        preview_dir = -1;
        yaw_vel = 0.0f;
        pitch_vel = 0.0f;
    }
    void apply_falloff(float dt) {
        if (std::fabs(yaw_vel) > 1e-5f || std::fabs(pitch_vel) > 1e-5f) {
            yaw = wrap_yaw(yaw + yaw_vel * dt);
            pitch = clamp_pitch(pitch + pitch_vel * dt);
            float t = std::clamp(dt / kFalloffTime, 0.0f, 1.0f);
            yaw_vel *= (1.0f - t);
            pitch_vel *= (1.0f - t);
            if (std::fabs(yaw_vel) < 1e-4f) yaw_vel = 0.0f;
            if (std::fabs(pitch_vel) < 1e-4f) pitch_vel = 0.0f;
        }
    }
};

CCR_API CcrInput* ccr_input_create(float width, float height, float dpi) {
    auto* in = new CcrInput();
    ccr_input_resize(in, width, height, dpi);
    return in;
}

CCR_API void ccr_input_destroy(CcrInput* in) { delete in; }

CCR_API void ccr_input_resize(CcrInput* in, float width, float height, float dpi) {
    if (!in) return;
    if (std::isfinite(width) && width >= 1.0f) in->width = width;
    if (std::isfinite(height) && height >= 1.0f) in->height = height;
    if (std::isfinite(dpi) && dpi > 10.0f) in->dpi = dpi;
}

CCR_API void ccr_input_reset(CcrInput* in) {
    if (!in) return;
    in->yaw = 0.0f;
    in->pitch = 0.0f;
    in->zoom = 1.0f;
    in->cancel_gestures();
}

CCR_API bool ccr_input_touch(CcrInput* in, const void* board, size_t size,
                             const CcrTouchPoint* pts, uint32_t count, float dt,
                             CcrInputAction* out_action) {
    if (!in) return false;
    CcrInputAction act{};
    float step = safe_dt(dt);

    // Reject invalid pointers or non-finite coordinates safely
    if (count > 0 && !pts) {
        in->cancel_gestures();
        if (out_action) *out_action = act;
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (!std::isfinite(pts[i].x) || !std::isfinite(pts[i].y)) {
            in->cancel_gestures();
            if (out_action) *out_action = act;
            return false;
        }
        if (pts[i].phase == 4) { // Cancelled: abort all active gestures and stop velocity
            in->cancel_gestures();
            if (out_action) *out_action = act;
            return true;
        }
    }

    if (count >= 3) {
        in->cancel_gestures();
        if (out_action) *out_action = act;
        return true;
    }

    if (count == 2) {
        // Two-finger gesture always cancels any in-progress 1-finger tile swipe.
        in->swiping_tile = false;
        in->selected_tile = -1;
        in->preview_dir = -1;
        in->primary_id = -1;

        float mx = 0.5f * (pts[0].x + pts[1].x);
        float my = 0.5f * (pts[0].y + pts[1].y);
        float dx = pts[1].x - pts[0].x;
        float dy = pts[1].y - pts[0].y;
        float dist = std::sqrt(dx * dx + dy * dy);

        bool ended = (pts[0].phase == 3 || pts[1].phase == 3);
        bool began = (pts[0].phase == 0 || pts[1].phase == 0 || !in->two_finger_active);
        if (began) {
            in->two_finger_active = true;
            in->dragging_camera = true;
            in->prev_mid_x = mx;
            in->prev_mid_y = my;
            in->prev_dist = dist;
            in->yaw_vel = 0.0f;
            in->pitch_vel = 0.0f;
        } else {
            float rad_per_px = (kAngleMultiplierDeg * kPi / 180.0f) / std::max(1.0f, in->width) * 2.0f;
            float mdx = mx - in->prev_mid_x;
            float mdy = my - in->prev_mid_y;
            float dyaw = mdx * rad_per_px;
            float dpitch = -mdy * rad_per_px;
            in->yaw = wrap_yaw(in->yaw + dyaw);
            in->pitch = clamp_pitch(in->pitch + dpitch);
            in->yaw_vel = dyaw / step;
            in->pitch_vel = dpitch / step;
            if (in->prev_dist > 10.0f && dist > 10.0f) {
                float ratio = 1.0f + ((dist / in->prev_dist) - 1.0f) * kZoomSensitivity;
                in->zoom = clamp_zoom(in->zoom * ratio);
            }
            in->prev_mid_x = mx;
            in->prev_mid_y = my;
            in->prev_dist = dist;
        }
        if (ended) {
            in->two_finger_active = false;
            in->dragging_camera = false;
        }
        if (out_action) *out_action = act;
        return true;
    }

    if (count == 1) {
        in->two_finger_active = false;
        const CcrTouchPoint& p = pts[0];
        if (p.phase == 0) { // Began
            in->yaw_vel = 0.0f;
            in->pitch_vel = 0.0f;
            in->primary_id = p.id;
            in->start_x = in->prev_x = p.x;
            in->start_y = in->prev_y = p.y;
            int32_t tile = (board && size > 0)
                               ? ccr_pick_tile(board, size, uint32_t(in->width), uint32_t(in->height),
                                               p.x, p.y, in->yaw, in->pitch, in->zoom)
                               : -1;
            if (tile >= 0) {
                in->swiping_tile = true;
                in->dragging_camera = false;
                in->selected_tile = tile;
                in->preview_dir = -1;
            } else {
                in->swiping_tile = false;
                in->dragging_camera = true;
                in->selected_tile = -1;
                in->preview_dir = -1;
            }
        } else if (p.phase == 1 || p.phase == 2) { // Moved / Stationary
            if (in->swiping_tile && p.id == in->primary_id) {
                float dx = p.x - in->start_x;
                float dy = p.y - in->start_y;
                float dist = std::sqrt(dx * dx + dy * dy);
                if (dist >= in->swipe_px() && board && size > 0) {
                    in->preview_dir = ccr_dir_for_screen_vector(
                        board, size, uint32_t(in->width), uint32_t(in->height),
                        in->yaw, in->pitch, in->zoom, in->selected_tile, dx, dy);
                } else {
                    in->preview_dir = -1;
                }
            } else if (in->dragging_camera && p.id == in->primary_id) {
                float rad_per_px = (kAngleMultiplierDeg * kPi / 180.0f) / std::max(1.0f, in->width) * 2.0f;
                float mdx = p.x - in->prev_x;
                float mdy = p.y - in->prev_y;
                float dyaw = mdx * rad_per_px;
                float dpitch = -mdy * rad_per_px;
                in->yaw = wrap_yaw(in->yaw + dyaw);
                in->pitch = clamp_pitch(in->pitch + dpitch);
                in->yaw_vel = dyaw / step;
                in->pitch_vel = dpitch / step;
            }
            in->prev_x = p.x;
            in->prev_y = p.y;
        } else if (p.phase == 3) { // Ended
            if (in->swiping_tile && p.id == in->primary_id) {
                float dx = p.x - in->start_x;
                float dy = p.y - in->start_y;
                float dist = std::sqrt(dx * dx + dy * dy);
                int32_t dir = in->preview_dir;
                if (dir < 0 && dist >= in->swipe_px() && board && size > 0) {
                    dir = ccr_dir_for_screen_vector(
                        board, size, uint32_t(in->width), uint32_t(in->height),
                        in->yaw, in->pitch, in->zoom, in->selected_tile, dx, dy);
                }
                if (dir >= 0) {
                    act = {1, in->selected_tile, dir, dx, dy}; // PlaceArrow
                } else if (dist <= in->tap_slop_px()) {
                    act = {2, in->selected_tile, -1, dx, dy}; // RemoveArrow
                }
            }
            in->swiping_tile = false;
            in->dragging_camera = false;
            in->primary_id = -1;
            in->selected_tile = -1;
            in->preview_dir = -1;
        }
        if (out_action) *out_action = act;
        return true;
    }

    // count == 0: decay camera momentum smoothly over m_falloffTime
    in->two_finger_active = false;
    in->dragging_camera = false;
    in->swiping_tile = false;
    in->primary_id = -1;
    in->selected_tile = -1;
    in->preview_dir = -1;
    in->apply_falloff(step);
    if (out_action) *out_action = act;
    return true;
}

CCR_API bool ccr_input_desktop(CcrInput* in, float cam_x, float cam_y, float zoom_delta, float dt) {
    if (!in || !std::isfinite(cam_x) || !std::isfinite(cam_y) || !std::isfinite(zoom_delta)) return false;
    float step = safe_dt(dt);
    float speed = kAngleMultiplierDeg * (kPi / 180.0f);
    if (std::fabs(cam_x) > 1e-4f || std::fabs(cam_y) > 1e-4f) {
        in->yaw = wrap_yaw(in->yaw + std::clamp(cam_x, -1.0f, 1.0f) * speed * step);
        in->pitch = clamp_pitch(in->pitch + std::clamp(cam_y, -1.0f, 1.0f) * speed * step);
        in->yaw_vel = 0.0f;
        in->pitch_vel = 0.0f;
    } else if (!in->dragging_camera) {
        in->apply_falloff(step);
    }
    if (std::fabs(zoom_delta) > 1e-5f) {
        in->zoom = clamp_zoom(in->zoom * (1.0f + zoom_delta * 0.12f * kZoomSensitivity));
    }
    return true;
}

CCR_API bool ccr_input_back(CcrInput* in, CcrInputAction* out_action) {
    if (!in || !out_action) return false;
    if (in->swiping_tile || in->dragging_camera || in->two_finger_active) {
        in->cancel_gestures();
        *out_action = {0, -1, -1, 0.0f, 0.0f};
        return true;
    }
    *out_action = {3, -1, -1, 0.0f, 0.0f}; // Back
    return true;
}

CCR_API bool ccr_input_state(const CcrInput* in, CcrInputState* out) {
    if (!in || !out) return false;
    out->yaw = in->yaw;
    out->pitch = in->pitch;
    out->zoom = in->zoom;
    out->selected_tile = in->selected_tile;
    out->preview_dir = in->preview_dir;
    out->dragging_camera = in->dragging_camera ? 1 : 0;
    out->swiping_tile = in->swiping_tile ? 1 : 0;
    out->reserved[0] = out->reserved[1] = 0;
    return true;
}
