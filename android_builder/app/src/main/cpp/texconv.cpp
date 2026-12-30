#include <algorithm>
#include <astcenc.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {
std::mutex g_astc_mtx;
unsigned int g_threads = 0;
astcenc_context* g_ctx[2] = { nullptr, nullptr };

unsigned int worker_count() {
    if (g_threads == 0) {
        unsigned int hw = std::thread::hardware_concurrency();
        g_threads = std::clamp(hw == 0 ? 4u : hw, 1u, 8u);
    }
    return g_threads;
}

astcenc_context* get_cached_ctx(int is_srgb) {
    const int idx = is_srgb ? 1 : 0;
    if (g_ctx[idx]) return g_ctx[idx];
    astcenc_config cfg{};
    const astcenc_profile profile = idx ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR;
    if (astcenc_config_init(profile, 6, 6, 1, ASTCENC_PRE_FASTEST, 0, &cfg) != ASTCENC_SUCCESS) {
        return nullptr;
    }
    astcenc_context* ctx = nullptr;
    if (astcenc_context_alloc(&cfg, worker_count(), &ctx) != ASTCENC_SUCCESS || !ctx) {
        return nullptr;
    }
    g_ctx[idx] = ctx;
    return ctx;
}
} // namespace

extern "C" {

__attribute__((visibility("default")))
int ccr_encode_astc6x6(const uint8_t* rgba, int w, int h, int is_srgb, uint8_t* out, int out_cap) {
    if (!rgba || !out || w <= 0 || h <= 0) return -1;
    const int bx = (w + 5) / 6;
    const int by = (h + 5) / 6;
    const int needed = bx * by * 16;
    if (out_cap < needed) return -2;

    std::lock_guard<std::mutex> lock(g_astc_mtx);
    astcenc_context* ctx = get_cached_ctx(is_srgb);
    if (!ctx) return -10;

    void* slices[1] = { const_cast<uint8_t*>(rgba) };
    astcenc_image img{};
    img.dim_x = static_cast<unsigned int>(w);
    img.dim_y = static_cast<unsigned int>(h);
    img.dim_z = 1;
    img.data_type = ASTCENC_TYPE_U8;
    img.data = slices;

    const astcenc_swizzle swizzle{ ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    astcenc_compress_reset(ctx);

    const unsigned int nthreads = worker_count();
    astcenc_error first_err = ASTCENC_SUCCESS;
    std::mutex err_mtx;
    std::vector<std::thread> workers;
    workers.reserve(nthreads > 1 ? nthreads - 1 : 0);
    for (unsigned int t = 1; t < nthreads; ++t) {
        workers.emplace_back([&, t]() {
            astcenc_error e = astcenc_compress_image(ctx, &img, &swizzle, out, static_cast<size_t>(needed), t);
            if (e != ASTCENC_SUCCESS) {
                std::lock_guard<std::mutex> el(err_mtx);
                if (first_err == ASTCENC_SUCCESS) first_err = e;
            }
        });
    }
    astcenc_error e0 = astcenc_compress_image(ctx, &img, &swizzle, out, static_cast<size_t>(needed), 0);
    for (auto& th : workers) th.join();
    if (e0 != ASTCENC_SUCCESS) return -50 - static_cast<int>(e0);
    if (first_err != ASTCENC_SUCCESS) return -50 - static_cast<int>(first_err);
    return needed;
}

} // extern "C"
