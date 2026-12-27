// Little-endian tile graph shared by the host tests and Android ARM64.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstddef>

struct Tile {
    float position[3], normal[3], direction[3];
    int32_t exits[4], height, ramp, type, variant;
};
static_assert(sizeof(Tile) == 68);

#if defined(_WIN32)
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

// Copy from potentially unaligned asset memory. No borrowed pointers escape.
API bool ccr_tile(const void* board, size_t size, uint32_t index, Tile* out) {
    if (!board || !out || size < 8 || std::memcmp(board, "CCR1", 4)) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    uint32_t count;
    std::memcpy(&count, data + 4, 4);
    if (count > 65536 || index >= count || size != 8 + count * sizeof(Tile)) return false;
    Tile tile;
    std::memcpy(&tile, data + 8 + index * sizeof(Tile), sizeof(Tile));
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(tile.position[i]) || !std::isfinite(tile.normal[i]) ||
            !std::isfinite(tile.direction[i])) return false;
    for (int next : tile.exits)
        if (next < -1 || next >= static_cast<int32_t>(count)) return false;
    *out = tile;
    return true;
}
