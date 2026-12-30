#include <algorithm>
#include <cstdint>
#include <cstring>

namespace {

// Standard PVRTC 4bpp Morton (Z-order) index for wrapped block coordinates (x, y).
inline uint32_t morton_index(int x, int y) {
    uint32_t v = 0;
    for (int i = 0; i < 16; ++i) {
        v |= ((uint32_t)((y >> i) & 1) << (2 * i)) |
             ((uint32_t)((x >> i) & 1) << (2 * i + 1));
    }
    return v;
}

inline int wrap_coord(int c, int size) {
    int r = c % size;
    return r < 0 ? r + size : r;
}

struct ColorRGBA {
    int r, g, b, a;
};

// Decode color A (low 16 bits of upper word: bit 15 = opaque flag, bit 0 = modulation flag).
inline ColorRGBA decode_color_a(uint32_t color_data) {
    if (color_data & 0x8000u) {
        // Opaque: 5-5-4 RGB (bit 0 is modulation mode flag, not color!)
        int r = (color_data >> 10) & 0x1F;
        int g = (color_data >> 5) & 0x1F;
        int b = (color_data >> 1) & 0xF;
        return {(r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 4) | b, 255};
    }
    // Translucent: 3-4-4-3 ARGB (bit 0 is modulation mode flag)
    int a = (color_data >> 12) & 0x7;
    int r = (color_data >> 8) & 0xF;
    int g = (color_data >> 4) & 0xF;
    int b = (color_data >> 1) & 0x7;
    return {(r << 4) | r, (g << 4) | g, (b << 5) | (b << 2) | (b >> 1), (a << 5) | (a << 2) | (a >> 1)};
}

// Decode color B (high 16 bits of upper word: bit 15 = opaque flag).
inline ColorRGBA decode_color_b(uint32_t color_data) {
    if (color_data & 0x8000u) {
        // Opaque: 5-5-5 RGB
        int r = (color_data >> 10) & 0x1F;
        int g = (color_data >> 5) & 0x1F;
        int b = color_data & 0x1F;
        return {(r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255};
    }
    // Translucent: 3-4-4-4 ARGB
    int a = (color_data >> 12) & 0x7;
    int r = (color_data >> 8) & 0xF;
    int g = (color_data >> 4) & 0xF;
    int b = color_data & 0xF;
    return {(r << 4) | r, (g << 4) | g, (b << 4) | b, (a << 5) | (a << 2) | (a >> 1)};
}

inline int lerp_u8_4x4(int c00, int c10, int c01, int c11, int fx, int fy) {
    // fx, fy in [0..3], weights out of 16.
    int top = c00 * (4 - fx) + c10 * fx;
    int bot = c01 * (4 - fx) + c11 * fx;
    return (top * (4 - fy) + bot * fy + 8) >> 4;
}

} // namespace

extern "C" {

#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
int ccr_decode_pvrtc4(const uint8_t* src, int w, int h, uint8_t* dst_rgba) {
    if (!src || !dst_rgba || w <= 0 || h <= 0) return -1;

    // PVRTC 4bpp block dimensions are 4x4 pixels; minimum encoded grid is 2x2 blocks (8x8 pixels).
    const int bw = std::max(2, (w + 3) >> 2);
    const int bh = std::max(2, (h + 3) >> 2);

    auto get_word = [&](int bx, int by) -> uint64_t {
        bx = wrap_coord(bx, bw);
        by = wrap_coord(by, bh);
        uint32_t idx = morton_index(bx, by);
        uint64_t word = 0;
        std::memcpy(&word, src + static_cast<size_t>(idx) * 8, 8);
        return word;
    };

    for (int y = 0; y < h; ++y) {
        const int by = y >> 2;
        const int ly = y & 3;
        // Shift center of block bilinear lattice by 2 pixels (half block).
        const int oy = (ly < 2) ? (by - 1) : by;
        const int fy = (ly < 2) ? (ly + 2) : (ly - 2);

        for (int x = 0; x < w; ++x) {
            const int bx = x >> 2;
            const int lx = x & 3;
            const int ox = (lx < 2) ? (bx - 1) : bx;
            const int fx = (lx < 2) ? (lx + 2) : (lx - 2);

            const uint64_t w00 = get_word(ox, oy);
            const uint64_t w10 = get_word(ox + 1, oy);
            const uint64_t w01 = get_word(ox, oy + 1);
            const uint64_t w11 = get_word(ox + 1, oy + 1);

            const uint32_t hi00 = static_cast<uint32_t>(w00 >> 32);
            const uint32_t hi10 = static_cast<uint32_t>(w10 >> 32);
            const uint32_t hi01 = static_cast<uint32_t>(w01 >> 32);
            const uint32_t hi11 = static_cast<uint32_t>(w11 >> 32);

            const ColorRGBA a00 = decode_color_a(hi00 & 0xFFFFu);
            const ColorRGBA a10 = decode_color_a(hi10 & 0xFFFFu);
            const ColorRGBA a01 = decode_color_a(hi01 & 0xFFFFu);
            const ColorRGBA a11 = decode_color_a(hi11 & 0xFFFFu);

            const ColorRGBA b00 = decode_color_b((hi00 >> 16) & 0xFFFFu);
            const ColorRGBA b10 = decode_color_b((hi10 >> 16) & 0xFFFFu);
            const ColorRGBA b01 = decode_color_b((hi01 >> 16) & 0xFFFFu);
            const ColorRGBA b11 = decode_color_b((hi11 >> 16) & 0xFFFFu);

            const ColorRGBA ca = {
                lerp_u8_4x4(a00.r, a10.r, a01.r, a11.r, fx, fy),
                lerp_u8_4x4(a00.g, a10.g, a01.g, a11.g, fx, fy),
                lerp_u8_4x4(a00.b, a10.b, a01.b, a11.b, fx, fy),
                lerp_u8_4x4(a00.a, a10.a, a01.a, a11.a, fx, fy),
            };
            const ColorRGBA cb = {
                lerp_u8_4x4(b00.r, b10.r, b01.r, b11.r, fx, fy),
                lerp_u8_4x4(b00.g, b10.g, b01.g, b11.g, fx, fy),
                lerp_u8_4x4(b00.b, b10.b, b01.b, b11.b, fx, fy),
                lerp_u8_4x4(b00.a, b10.a, b01.a, b11.a, fx, fy),
            };

            const uint64_t center = get_word(bx, by);
            const uint32_t mod_bits = static_cast<uint32_t>(center & 0xFFFFFFFFu);
            const uint32_t punch_mode = static_cast<uint32_t>((center >> 32) & 1u);
            const int bit_pos = (ly * 4 + lx) * 2;
            const uint32_t mv = (mod_bits >> bit_pos) & 3u;

            static const int kModWeights[4] = {0, 3, 5, 8};
            static const int kPunchWeights[4] = {0, 4, 4, 8};
            const int weight = punch_mode ? kPunchWeights[mv] : kModWeights[mv];
            const bool zero_alpha = (punch_mode != 0 && mv == 2);

            uint8_t* out = dst_rgba + (static_cast<size_t>(y) * w + x) * 4;
            out[0] = static_cast<uint8_t>((ca.r * (8 - weight) + cb.r * weight + 4) >> 3);
            out[1] = static_cast<uint8_t>((ca.g * (8 - weight) + cb.g * weight + 4) >> 3);
            out[2] = static_cast<uint8_t>((ca.b * (8 - weight) + cb.b * weight + 4) >> 3);
            out[3] = zero_alpha ? 0u : static_cast<uint8_t>((ca.a * (8 - weight) + cb.a * weight + 4) >> 3);
        }
    }
    return 0;
}

} // extern "C"
