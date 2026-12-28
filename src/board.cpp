// Portable board reader, 3D framebuffer renderer, touch tile picker, and
// deterministic movement simulator shared by host tests and Android ARM64.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

struct BoardHeader {
    char magic[4];
    uint32_t tile_count, fence_count, bridge_count, bridge_node_count;
    uint32_t entity_count, spawn_count, path_node_count, condition_count;
    uint32_t mode;
    int32_t arrows[5], level_time_sec, score_2star, score_3star, seed, camera_flags;
    float camera_pos[3];
};
static_assert(sizeof(BoardHeader) == 92);

struct Tile {
    float position[3], normal[3], direction[3];
    int32_t exits[4], height, ramp, type, variant;
};
static_assert(sizeof(Tile) == 68);

struct Fence { int32_t node_a, node_b, type; };
static_assert(sizeof(Fence) == 12);

struct Bridge { int32_t start, count, type; };
static_assert(sizeof(Bridge) == 12);

struct Entity {
    uint16_t kind, flags;
    int32_t node_id, direction, target_node, param0, param1, extra_start, extra_count;
    float radius;
};
static_assert(sizeof(Entity) == 36);

struct SpawnItem { int32_t unit_type, count, flags; float start_time; };
static_assert(sizeof(SpawnItem) == 16);

struct Condition {
    uint8_t tier, condition_type, unit_type, item_type, negative_unit_type, invert;
    uint16_t reserved;
    int32_t count, percentage_loss, msg1, msg2, msg_eval;
};
static_assert(sizeof(Condition) == 28);

struct SimUnit {
    int32_t id;
    int32_t unit_type;   // 0 = ChuChu, 1 = KapuKapu
    int32_t node_from;
    int32_t node_to;
    int32_t direction;   // outgoing exit index
    int32_t state;       // 0 = active, 1 = rescued, 2 = dead
};
static_assert(sizeof(SimUnit) == 24);

struct SimStatus {
    uint32_t tick;
    uint32_t active_units;
    uint32_t rescued_chuchus;
    uint32_t dead_chuchus;
    uint32_t arrows_placed;
    int32_t outcome;     // 0 = running, 1 = win, -1 = fail
};
static_assert(sizeof(SimStatus) == 24);

#if defined(_WIN32)
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

namespace {

struct Vec3 {
    float x, y, z;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 normalize(Vec3 a) {
    float len = std::sqrt(dot(a, a));
    return len > 1e-6f ? a * (1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
}
inline bool finite3(const float v[3]) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

struct Sections {
    BoardHeader hdr{};
    size_t tiles_off = 0, fences_off = 0, bridges_off = 0, bnodes_off = 0;
    size_t entities_off = 0, spawns_off = 0, pnodes_off = 0, conds_off = 0;
};

bool parse_ccr2(const void* board, size_t size, Sections* out) {
    if (!board || size < sizeof(BoardHeader) || std::memcmp(board, "CCR2", 4) != 0) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    BoardHeader h{};
    std::memcpy(&h, data, sizeof(BoardHeader));
    if (h.tile_count == 0 || h.tile_count > 65536 || h.fence_count > 262144 ||
        h.bridge_count > 65536 || h.bridge_node_count > 262144 || h.entity_count > 65536 ||
        h.spawn_count > 65536 || h.path_node_count > 262144 || h.condition_count > 4096)
        return false;
    if (!finite3(h.camera_pos)) return false;

    size_t off = sizeof(BoardHeader);
    Sections s{};
    s.hdr = h;
    s.tiles_off = off;    off += size_t(h.tile_count) * sizeof(Tile);
    s.fences_off = off;   off += size_t(h.fence_count) * sizeof(Fence);
    s.bridges_off = off;  off += size_t(h.bridge_count) * sizeof(Bridge);
    s.bnodes_off = off;   off += size_t(h.bridge_node_count) * sizeof(int32_t);
    s.entities_off = off; off += size_t(h.entity_count) * sizeof(Entity);
    s.spawns_off = off;   off += size_t(h.spawn_count) * sizeof(SpawnItem);
    s.pnodes_off = off;   off += size_t(h.path_node_count) * sizeof(int32_t);
    s.conds_off = off;    off += size_t(h.condition_count) * sizeof(Condition);
    if (off != size) return false;

    const int32_t n = static_cast<int32_t>(h.tile_count);
    for (uint32_t i = 0; i < h.tile_count; ++i) {
        Tile t{};
        std::memcpy(&t, data + s.tiles_off + i * sizeof(Tile), sizeof(Tile));
        if (!finite3(t.position) || !finite3(t.normal) || !finite3(t.direction)) return false;
        for (int next : t.exits) if (next < -1 || next >= n) return false;
        if (t.ramp < -1 || t.ramp >= 4) return false;
    }
    for (uint32_t i = 0; i < h.fence_count; ++i) {
        Fence f{};
        std::memcpy(&f, data + s.fences_off + i * sizeof(Fence), sizeof(Fence));
        if (f.node_a < 0 || f.node_a >= n || f.node_b < 0 || f.node_b >= n) return false;
    }
    for (uint32_t i = 0; i < h.bridge_count; ++i) {
        Bridge b{};
        std::memcpy(&b, data + s.bridges_off + i * sizeof(Bridge), sizeof(Bridge));
        if (b.start < 0 || b.count < 0 || uint64_t(b.start) + uint64_t(b.count) > h.bridge_node_count)
            return false;
    }
    for (uint32_t i = 0; i < h.bridge_node_count; ++i) {
        int32_t id = 0;
        std::memcpy(&id, data + s.bnodes_off + i * sizeof(int32_t), sizeof(int32_t));
        if (id < 0 || id >= n) return false;
    }
    for (uint32_t i = 0; i < h.entity_count; ++i) {
        Entity e{};
        std::memcpy(&e, data + s.entities_off + i * sizeof(Entity), sizeof(Entity));
        if (e.node_id < -1 || e.node_id >= n || e.target_node < -1 || e.target_node >= n) return false;
        if (!std::isfinite(e.radius)) return false;
        if (e.kind == 7) {
            if (e.extra_start < 0 || e.extra_count < 0 ||
                uint64_t(e.extra_start) + uint64_t(e.extra_count) > h.spawn_count) return false;
        } else if (e.kind == 11 || e.kind == 12) {
            if (e.extra_start < 0 || e.extra_count < 0 ||
                uint64_t(e.extra_start) + uint64_t(e.extra_count) > h.path_node_count) return false;
        }
    }
    for (uint32_t i = 0; i < h.spawn_count; ++i) {
        SpawnItem sp{};
        std::memcpy(&sp, data + s.spawns_off + i * sizeof(SpawnItem), sizeof(SpawnItem));
        if (!std::isfinite(sp.start_time)) return false;
    }
    for (uint32_t i = 0; i < h.path_node_count; ++i) {
        int32_t id = 0;
        std::memcpy(&id, data + s.pnodes_off + i * sizeof(int32_t), sizeof(int32_t));
        if (id < 0 || id >= n) return false;
    }
    if (out) *out = s;
    return true;
}

template <class T>
T read_at(const unsigned char* data, size_t base, uint32_t index) {
    T v{};
    std::memcpy(&v, data + base + size_t(index) * sizeof(T), sizeof(T));
    return v;
}

// Shared orthographic-style 3D board camera matching board_preview.py framing + yaw/pitch/zoom.
struct Camera {
    Vec3 center, eye, right, up;
    float cx, cy, scale;
    uint32_t width, height;
};

Camera make_camera(const unsigned char* data, const Sections& s,
                   uint32_t width, uint32_t height, float yaw, float pitch, float zoom) {
    Vec3 minp{1e30f, 1e30f, 1e30f}, maxp{-1e30f, -1e30f, -1e30f};
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i) {
        Tile t = read_at<Tile>(data, s.tiles_off, i);
        minp.x = std::min(minp.x, t.position[0]); maxp.x = std::max(maxp.x, t.position[0]);
        minp.y = std::min(minp.y, t.position[1]); maxp.y = std::max(maxp.y, t.position[1]);
        minp.z = std::min(minp.z, t.position[2]); maxp.z = std::max(maxp.z, t.position[2]);
    }
    Vec3 center = (minp + maxp) * 0.5f;
    Vec3 base_eye{-0.35f, 1.0f, -0.8f};
    if (s.hdr.camera_flags != 0) {
        Vec3 cp{s.hdr.camera_pos[0], s.hdr.camera_pos[1], s.hdr.camera_pos[2]};
        Vec3 rel = cp - center;
        if (dot(rel, rel) > 1e-4f) base_eye = rel;
    }
    Vec3 e = normalize(base_eye);
    // Apply yaw around world Y
    float cy_ = std::cos(yaw), sy_ = std::sin(yaw);
    e = {e.x * cy_ + e.z * sy_, e.y, -e.x * sy_ + e.z * cy_};
    Vec3 right = std::fabs(e.y) < 0.99f ? normalize(cross(e, {0.0f, 1.0f, 0.0f})) : Vec3{1.0f, 0.0f, 0.0f};
    Vec3 up = normalize(cross(right, e));
    // Apply pitch around camera right
    float cp_ = std::cos(pitch), sp_ = std::sin(pitch);
    Vec3 e2 = normalize(e * cp_ + up * sp_);
    Vec3 up2 = normalize(cross(right, e2));

    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i) {
        Tile t = read_at<Tile>(data, s.tiles_off, i);
        Vec3 p = Vec3{t.position[0], t.position[1], t.position[2]} - center;
        float px = dot(p, right), py = dot(p, up2);
        minx = std::min(minx, px - 0.65f); maxx = std::max(maxx, px + 0.65f);
        miny = std::min(miny, py - 0.65f); maxy = std::max(maxy, py + 0.65f);
    }
    float spanx = std::max(0.5f, maxx - minx), spany = std::max(0.5f, maxy - miny);
    float z = std::clamp(std::isfinite(zoom) && zoom > 0.0f ? zoom : 1.0f, 0.25f, 4.0f);
    float scale = std::min(width * 0.82f / spanx, height * 0.82f / spany) * z;
    return {center, e2, right, up2, width * 0.5f - (minx + maxx) * 0.5f * scale,
            height * 0.5f + (miny + maxy) * 0.5f * scale, scale, width, height};
}

inline void project(const Camera& cam, Vec3 world, float& sx, float& sy, float& depth) {
    Vec3 r = world - cam.center;
    sx = cam.cx + dot(r, cam.right) * cam.scale;
    sy = cam.cy - dot(r, cam.up) * cam.scale;
    depth = dot(r, cam.eye); // larger = closer to camera
}

inline uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16) | (uint32_t(a) << 24);
}

void draw_tri(uint32_t* rgba, float* zbuf, uint32_t w, uint32_t h,
              float x0, float y0, float z0, float x1, float y1, float z1,
              float x2, float y2, float z2, uint32_t color) {
    float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) < 1e-4f) return;
    int minx = std::max(0, int(std::floor(std::min({x0, x1, x2}))));
    int maxx = std::min(int(w) - 1, int(std::ceil(std::max({x0, x1, x2}))));
    int miny = std::max(0, int(std::floor(std::min({y0, y1, y2}))));
    int maxy = std::min(int(h) - 1, int(std::ceil(std::max({y0, y1, y2}))));
    float inv = 1.0f / area;
    for (int y = miny; y <= maxy; ++y) {
        float py = y + 0.5f;
        for (int x = minx; x <= maxx; ++x) {
            float px = x + 0.5f;
            float w0 = ((x1 - px) * (y2 - py) - (y1 - py) * (x2 - px)) * inv;
            float w1 = ((x2 - px) * (y0 - py) - (y2 - py) * (x0 - px)) * inv;
            float w2 = 1.0f - w0 - w1;
            if (w0 >= -1e-4f && w1 >= -1e-4f && w2 >= -1e-4f) {
                float z = w0 * z0 + w1 * z1 + w2 * z2;
                size_t idx = size_t(y) * w + x;
                if (z > zbuf[idx]) {
                    zbuf[idx] = z;
                    rgba[idx] = color;
                }
            }
        }
    }
}

void draw_quad(uint32_t* rgba, float* zbuf, uint32_t w, uint32_t h, const Camera& cam,
               const Vec3 q[4], uint32_t color, float z_bias = 0.0f) {
    float sx[4], sy[4], sz[4];
    for (int i = 0; i < 4; ++i) {
        project(cam, q[i], sx[i], sy[i], sz[i]);
        sz[i] += z_bias;
    }
    draw_tri(rgba, zbuf, w, h, sx[0], sy[0], sz[0], sx[1], sy[1], sz[1], sx[2], sy[2], sz[2], color);
    draw_tri(rgba, zbuf, w, h, sx[0], sy[0], sz[0], sx[2], sy[2], sz[2], sx[3], sy[3], sz[3], color);
}

bool point_in_tri_2d(float px, float py, float x0, float y0, float x1, float y1, float x2, float y2, float& b0, float& b1, float& b2) {
    float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) < 1e-4f) return false;
    float inv = 1.0f / area;
    b0 = ((x1 - px) * (y2 - py) - (y1 - py) * (x2 - px)) * inv;
    b1 = ((x2 - px) * (y0 - py) - (y2 - py) * (x0 - px)) * inv;
    b2 = 1.0f - b0 - b1;
    return b0 >= -1e-3f && b1 >= -1e-3f && b2 >= -1e-3f;
}

// Compute the 4 world-space exit directions for a tile matching GameFieldNode.
// Exit 0..3 correspond to node.exits[0..3] oriented along +u, +right, -u, -right
// (refined by actual neighbor vectors when present).
void tile_basis(const Tile& t, Vec3& n, Vec3& u, Vec3& r) {
    n = normalize({t.normal[0], t.normal[1], t.normal[2]});
    u = normalize({t.direction[0], t.direction[1], t.direction[2]});
    // Unity left-handed Cross(normal, forward) = right
    r = normalize(cross(n, u));
    u = normalize(cross(r, n));
}

Vec3 tile_exit_dir(const std::vector<Tile>& tiles, int32_t id, int32_t e) {
    const Tile& t = tiles[id];
    Vec3 n, u, r;
    tile_basis(t, n, u, r);
    int32_t nb = t.exits[e];
    if (nb >= 0 && nb < int32_t(tiles.size())) {
        Vec3 d = Vec3{tiles[nb].position[0] - t.position[0],
                      tiles[nb].position[1] - t.position[1],
                      tiles[nb].position[2] - t.position[2]};
        // Project onto tangent plane of tile `id`
        d = d - n * dot(d, n);
        if (dot(d, d) > 1e-4f) return normalize(d);
    }
    // Fallback basis order matching GameFieldNode: 0=+r (cross(n,u)), 1=+u, 2=-r, 3=-u
    switch (e & 3) {
        case 0: return r;
        case 1: return u;
        case 2: return r * -1.0f;
        default: return u * -1.0f;
    }
}

int32_t exit_index_for_dir(const std::vector<Tile>& tiles, int32_t id, Vec3 dir) {
    int32_t best = 0;
    float best_dot = -1e30f;
    for (int32_t e = 0; e < 4; ++e) {
        float d = dot(tile_exit_dir(tiles, id, e), dir);
        if (d > best_dot) { best_dot = d; best = e; }
    }
    return best;
}

constexpr int32_t OPP[4] = {2, 3, 0, 1};

struct ArrowState {
    int32_t direction = -1; // -1 = none, 0..3 = exit index
    int32_t hp = 0;         // 2 = full, 1 = damaged by KapuKapu, 0 = gone
};

struct BridgeLink {
    int32_t next_node = -1;
};

} // namespace

struct CcrSim {
    BoardHeader hdr{};
    std::vector<Tile> tiles;
    std::vector<uint8_t> fence_mask; // 4 bits per tile (bit e = fence blocking exit e)
    std::vector<int32_t> bridge_next; // size tile_count*4, -1 if no bridge on (node, exit)
    std::vector<int32_t> rocket_cap;  // >=0 if rocket on tile, -1 otherwise
    std::vector<int32_t> hazard_mask; // 1 = lethal hazard (void/active spikes)
    std::vector<ArrowState> arrows;
    std::vector<SimUnit> units;
    uint32_t tick = 0;
    uint32_t rescued_chuchus = 0;
    uint32_t dead_chuchus = 0;
    uint32_t arrows_placed = 0;
    int32_t outcome = 0;

    bool can_exit(int32_t node, int32_t exit_idx) const {
        if (node < 0 || node >= int32_t(tiles.size()) || exit_idx < 0 || exit_idx >= 4) return false;
        if (fence_mask[node] & (1u << exit_idx)) return false;
        if (bridge_next[node * 4 + exit_idx] >= 0) return true;
        int32_t next = tiles[node].exits[exit_idx];
        if (next < 0 || next >= int32_t(tiles.size())) return false;
        if (tiles[node].type == 1 || tiles[next].type == 1) return false;
        int32_t ramp = tiles[node].ramp;
        int32_t h = tiles[node].height;
        int32_t nh = tiles[next].height;
        if (ramp == -1) return nh <= h;
        if (ramp == exit_idx) return nh <= h + 1;
        return exit_idx == OPP[ramp] && nh <= h;
    }

    int32_t choose_exit(int32_t node, int32_t incoming_exit) const {
        int32_t eff_inc = incoming_exit;
        if (arrows[node].direction >= 0 && arrows[node].hp > 0) {
            eff_inc = OPP[arrows[node].direction];
        }
        // Matches GameFieldNode::CalculateFwdExitFromIncomingExit (0x69e720):
        // 1) Straight: -exitDir[eff_inc]
        // 2) Right:    -Cross(exitDir[fwd], normal) = Cross(normal, exitDir[fwd])
        // 3) Left:     -Right
        // 4) Back:     eff_inc
        Vec3 n = normalize({tiles[node].normal[0], tiles[node].normal[1], tiles[node].normal[2]});
        Vec3 inc_dir = tile_exit_dir(tiles, node, eff_inc);
        int32_t fwd = exit_index_for_dir(tiles, node, inc_dir * -1.0f);
        if (can_exit(node, fwd)) return fwd;
        Vec3 fwd_dir = tile_exit_dir(tiles, node, fwd);
        Vec3 right_dir = normalize(cross(n, fwd_dir));
        int32_t right_e = exit_index_for_dir(tiles, node, right_dir);
        if (can_exit(node, right_e)) return right_e;
        int32_t left_e = exit_index_for_dir(tiles, node, right_dir * -1.0f);
        if (can_exit(node, left_e)) return left_e;
        if (can_exit(node, eff_inc)) return eff_inc;
        return -1;
    }

    int32_t incoming_exit(int32_t node, int32_t prev_node, int32_t prev_dir) const {
        if (prev_node >= 0 && prev_node != node) {
            for (int32_t e = 0; e < 4; ++e) {
                if (tiles[node].exits[e] == prev_node) return e;
            }
            // Fallback across bridges or curved seams: closest exit to (prev_pos - cur_pos)
            Vec3 d{tiles[prev_node].position[0] - tiles[node].position[0],
                   tiles[prev_node].position[1] - tiles[node].position[1],
                   tiles[prev_node].position[2] - tiles[node].position[2]};
            if (dot(d, d) > 1e-4f) return exit_index_for_dir(tiles, node, normalize(d));
        }
        return OPP[prev_dir & 3];
    }

    void add_fence(int32_t a, int32_t b) {
        if (a < 0 || a >= int32_t(tiles.size()) || b < 0 || b >= int32_t(tiles.size())) return;
        for (int32_t e = 0; e < 4; ++e) {
            if (tiles[a].exits[e] == b) fence_mask[a] |= uint8_t(1u << e);
            if (tiles[b].exits[e] == a) fence_mask[b] |= uint8_t(1u << e);
        }
    }

    void step_once() {
        ++tick;
        // 1. Determine outgoing exit & target node for each active unit (deterministic turn step)
        for (auto& u : units) {
            if (u.state != 0) continue;
            int32_t cur = u.node_to;
            // Arrival interactions on `cur`
            if (rocket_cap[cur] > 0 && u.unit_type == 0) {
                u.state = 1;
                ++rescued_chuchus;
                continue;
            }
            if (hazard_mask[cur]) {
                u.state = 2;
                if (u.unit_type == 0) ++dead_chuchus;
                continue;
            }
            int32_t inc = (tick == 1 && u.node_from == cur)
                              ? OPP[u.direction & 3]
                              : incoming_exit(cur, u.node_from, u.direction);
            // KapuKapu degrades arrow on arrival (after using its direction on this turn)
            bool kapu_hit_arrow = (u.unit_type == 1 && arrows[cur].direction >= 0 && arrows[cur].hp > 0);
            int32_t out_e = choose_exit(cur, inc);
            if (kapu_hit_arrow) {
                --arrows[cur].hp;
                if (arrows[cur].hp <= 0) arrows[cur].direction = -1;
            }
            u.node_from = cur;
            if (out_e < 0) {
                continue;
            }
            u.direction = out_e;
            int32_t next = bridge_next[cur * 4 + out_e];
            if (next < 0) next = tiles[cur].exits[out_e];
            if (next >= 0 && next < int32_t(tiles.size())) {
                u.node_to = next;
                if (rocket_cap[next] > 0 && u.unit_type == 0) {
                    u.state = 1;
                    ++rescued_chuchus;
                } else if (hazard_mask[next]) {
                    u.state = 2;
                    if (u.unit_type == 0) ++dead_chuchus;
                }
            }
        }
        // 2. KapuKapu vs ChuChu collision (same tile or head-on swap)
        for (size_t i = 0; i < units.size(); ++i) {
            if (units[i].state != 0 || units[i].unit_type != 1) continue;
            for (size_t j = 0; j < units.size(); ++j) {
                if (units[j].state != 0 || units[j].unit_type != 0) continue;
                bool same = (units[i].node_to == units[j].node_to);
                bool swap = (units[i].node_from == units[j].node_to && units[i].node_to == units[j].node_from);
                if (same || swap) {
                    units[j].state = 2;
                    ++dead_chuchus;
                }
            }
        }
        // 3. Evaluate simple puzzle outcome (all ChuChus rescued = win, any ChuChu dead = fail)
        uint32_t remaining_chuchus = 0;
        for (const auto& u : units) {
            if (u.state == 0 && u.unit_type == 0) ++remaining_chuchus;
        }
        if (dead_chuchus > 0) outcome = -1;
        else if (remaining_chuchus == 0 && rescued_chuchus > 0) outcome = 1;
    }
};

// ---------------- C API: Readers ----------------

API bool ccr_board_info(const void* board, size_t size, BoardHeader* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s)) return false;
    *out = s.hdr;
    return true;
}

// Backward-compatible CCR1 + full CCR2 tile reader.
API bool ccr_tile(const void* board, size_t size, uint32_t index, Tile* out) {
    if (!board || !out || size < 8) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    if (std::memcmp(data, "CCR1", 4) == 0) {
        uint32_t count = 0;
        std::memcpy(&count, data + 4, 4);
        if (count == 0 || count > 65536 || index >= count || size != 8 + size_t(count) * sizeof(Tile))
            return false;
        Tile tile = read_at<Tile>(data, 8, index);
        if (!finite3(tile.position) || !finite3(tile.normal) || !finite3(tile.direction)) return false;
        for (int next : tile.exits) if (next < -1 || next >= int32_t(count)) return false;
        *out = tile;
        return true;
    }
    Sections s{};
    if (!parse_ccr2(board, size, &s) || index >= s.hdr.tile_count) return false;
    *out = read_at<Tile>(data, s.tiles_off, index);
    return true;
}

API bool ccr_fence(const void* board, size_t size, uint32_t index, Fence* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.fence_count) return false;
    *out = read_at<Fence>(static_cast<const unsigned char*>(board), s.fences_off, index);
    return true;
}

API bool ccr_bridge(const void* board, size_t size, uint32_t index, Bridge* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.bridge_count) return false;
    *out = read_at<Bridge>(static_cast<const unsigned char*>(board), s.bridges_off, index);
    return true;
}

API bool ccr_bridge_node(const void* board, size_t size, uint32_t index, int32_t* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.bridge_node_count) return false;
    *out = read_at<int32_t>(static_cast<const unsigned char*>(board), s.bnodes_off, index);
    return true;
}

API bool ccr_entity(const void* board, size_t size, uint32_t index, Entity* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.entity_count) return false;
    *out = read_at<Entity>(static_cast<const unsigned char*>(board), s.entities_off, index);
    return true;
}

API bool ccr_spawn_item(const void* board, size_t size, uint32_t index, SpawnItem* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.spawn_count) return false;
    *out = read_at<SpawnItem>(static_cast<const unsigned char*>(board), s.spawns_off, index);
    return true;
}

API bool ccr_path_node(const void* board, size_t size, uint32_t index, int32_t* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.path_node_count) return false;
    *out = read_at<int32_t>(static_cast<const unsigned char*>(board), s.pnodes_off, index);
    return true;
}

API bool ccr_condition(const void* board, size_t size, uint32_t index, Condition* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.condition_count) return false;
    *out = read_at<Condition>(static_cast<const unsigned char*>(board), s.conds_off, index);
    return true;
}

// ---------------- C API: One-Board 3D Renderer & Touch Tile Picker ----------------

API bool ccr_project_tile(const void* board, size_t size, uint32_t width, uint32_t height,
                          float yaw, float pitch, float zoom, uint32_t tile_index,
                          float* out_x, float* out_y) {
    Sections s{};
    if (!out_x || !out_y || width == 0 || height == 0 || !parse_ccr2(board, size, &s)) return false;
    if (tile_index >= s.hdr.tile_count) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    Camera cam = make_camera(data, s, width, height, yaw, pitch, zoom);
    Tile t = read_at<Tile>(data, s.tiles_off, tile_index);
    float sx = 0, sy = 0, sz = 0;
    project(cam, {t.position[0], t.position[1], t.position[2]}, sx, sy, sz);
    *out_x = sx;
    *out_y = sy;
    return true;
}

API int32_t ccr_pick_tile(const void* board, size_t size, uint32_t width, uint32_t height,
                          float touch_x, float touch_y, float yaw, float pitch, float zoom) {
    Sections s{};
    if (width == 0 || height == 0 || !std::isfinite(touch_x) || !std::isfinite(touch_y) ||
        !parse_ccr2(board, size, &s)) return -1;
    const auto* data = static_cast<const unsigned char*>(board);
    Camera cam = make_camera(data, s, width, height, yaw, pitch, zoom);
    int32_t best = -1;
    float best_z = -1e30f;
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i) {
        Tile t = read_at<Tile>(data, s.tiles_off, i);
        if (t.type == 1) continue; // skip void/hole tiles
        Vec3 n, u, r;
        tile_basis(t, n, u, r);
        if (dot(n, cam.eye) <= 0.05f) continue; // back-facing tile on 3D cube/sphere
        Vec3 pos{t.position[0], t.position[1], t.position[2]};
        Vec3 q[4] = {
            pos - u * 0.5f - r * 0.5f,
            pos + u * 0.5f - r * 0.5f,
            pos + u * 0.5f + r * 0.5f,
            pos - u * 0.5f + r * 0.5f,
        };
        float sx[4], sy[4], sz[4];
        for (int k = 0; k < 4; ++k) project(cam, q[k], sx[k], sy[k], sz[k]);
        float b0, b1, b2;
        if (point_in_tri_2d(touch_x, touch_y, sx[0], sy[0], sx[1], sy[1], sx[2], sy[2], b0, b1, b2)) {
            float z = b0 * sz[0] + b1 * sz[1] + b2 * sz[2];
            if (z > best_z) { best_z = z; best = int32_t(i); }
        } else if (point_in_tri_2d(touch_x, touch_y, sx[0], sy[0], sx[2], sy[2], sx[3], sy[3], b0, b1, b2)) {
            float z = b0 * sz[0] + b1 * sz[2] + b2 * sz[3];
            if (z > best_z) { best_z = z; best = int32_t(i); }
        }
    }
    return best;
}

API bool ccr_render_board(const void* board, size_t size, uint32_t* rgba,
                          uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                          int32_t selected_tile) {
    Sections s{};
    if (!rgba || width == 0 || height == 0 || width > 4096 || height > 4096 ||
        !parse_ccr2(board, size, &s)) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    Camera cam = make_camera(data, s, width, height, yaw, pitch, zoom);
    std::vector<float> zbuf(size_t(width) * height, -1e30f);
    std::fill_n(rgba, size_t(width) * height, pack_rgba(18, 24, 52));

    // 1. Tiles
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i) {
        Tile t = read_at<Tile>(data, s.tiles_off, i);
        Vec3 n, u, r;
        tile_basis(t, n, u, r);
        float light = 0.42f + 0.58f * std::max(0.0f, dot(n, cam.eye));
        Vec3 pos{t.position[0], t.position[1], t.position[2]};
        uint8_t cr, cg, cb;
        if (int32_t(i) == selected_tile) {
            cr = 255; cg = 224; cb = 72;
        } else if (t.type == 1) {
            cr = 44; cg = 38; cb = 66;
        } else if (t.ramp >= 0) {
            cr = 188; cg = 198; cb = 212;
        } else if ((t.variant & 1) == 0) {
            cr = 62; cg = 205; cb = 248;
        } else {
            cr = 112; cg = 132; cb = 220;
        }
        uint32_t col = pack_rgba(uint8_t(cr * light), uint8_t(cg * light), uint8_t(cb * light));
        uint32_t border = pack_rgba(uint8_t(24 * light), uint8_t(36 * light), uint8_t(76 * light));
        Vec3 outer[4] = {
            pos - u * 0.50f - r * 0.50f, pos + u * 0.50f - r * 0.50f,
            pos + u * 0.50f + r * 0.50f, pos - u * 0.50f + r * 0.50f,
        };
        Vec3 inner[4] = {
            pos - u * 0.45f - r * 0.45f, pos + u * 0.45f - r * 0.45f,
            pos + u * 0.45f + r * 0.45f, pos - u * 0.45f + r * 0.45f,
        };
        draw_quad(rgba, zbuf.data(), width, height, cam, outer, border, 0.0f);
        draw_quad(rgba, zbuf.data(), width, height, cam, inner, col, 0.01f);
    }

    // 2. Bridges
    for (uint32_t bi = 0; bi < s.hdr.bridge_count; ++bi) {
        Bridge b = read_at<Bridge>(data, s.bridges_off, bi);
        for (int32_t k = 0; k + 1 < b.count; ++k) {
            int32_t id0 = read_at<int32_t>(data, s.bnodes_off, uint32_t(b.start + k));
            int32_t id1 = read_at<int32_t>(data, s.bnodes_off, uint32_t(b.start + k + 1));
            Tile t0 = read_at<Tile>(data, s.tiles_off, uint32_t(id0));
            Tile t1 = read_at<Tile>(data, s.tiles_off, uint32_t(id1));
            Vec3 p0{t0.position[0], t0.position[1], t0.position[2]};
            Vec3 p1{t1.position[0], t1.position[1], t1.position[2]};
            Vec3 n = normalize({t0.normal[0], t0.normal[1], t0.normal[2]});
            Vec3 seg = normalize(p1 - p0);
            Vec3 side = normalize(cross(n, seg)) * (b.type == 1 ? 0.14f : 0.30f);
            Vec3 q[4] = {p0 - side + n * 0.05f, p1 - side + n * 0.05f,
                         p1 + side + n * 0.05f, p0 + side + n * 0.05f};
            uint32_t col = b.type == 1 ? pack_rgba(210, 140, 62) : pack_rgba(160, 175, 190);
            draw_quad(rgba, zbuf.data(), width, height, cam, q, col, 0.04f);
        }
    }

    // 3. Fences
    for (uint32_t fi = 0; fi < s.hdr.fence_count; ++fi) {
        Fence f = read_at<Fence>(data, s.fences_off, fi);
        Tile ta = read_at<Tile>(data, s.tiles_off, uint32_t(f.node_a));
        Tile tb = read_at<Tile>(data, s.tiles_off, uint32_t(f.node_b));
        Vec3 pa{ta.position[0], ta.position[1], ta.position[2]};
        Vec3 pb{tb.position[0], tb.position[1], tb.position[2]};
        Vec3 mid = (pa + pb) * 0.5f;
        Vec3 n = normalize({ta.normal[0], ta.normal[1], ta.normal[2]});
        Vec3 ab = normalize(pb - pa);
        Vec3 along = normalize(cross(n, ab)) * 0.48f;
        Vec3 thick = ab * 0.07f;
        Vec3 q[4] = {
            mid - along - thick + n * 0.12f, mid + along - thick + n * 0.12f,
            mid + along + thick + n * 0.12f, mid - along + thick + n * 0.12f,
        };
        draw_quad(rgba, zbuf.data(), width, height, cam, q, pack_rgba(246, 200, 68), 0.08f);
    }

    // 4. Entities (Rockets, ChuChus, KapuKapus, Active Arrows, Hazards)
    for (uint32_t ei = 0; ei < s.hdr.entity_count; ++ei) {
        Entity e = read_at<Entity>(data, s.entities_off, ei);
        if (e.node_id < 0 || e.node_id >= int32_t(s.hdr.tile_count)) continue;
        if (e.kind == 6 && !(e.flags & 1u)) continue; // skip inactive solution hint arrows
        Tile t = read_at<Tile>(data, s.tiles_off, uint32_t(e.node_id));
        Vec3 n, u, r;
        tile_basis(t, n, u, r);
        Vec3 pos = Vec3{t.position[0], t.position[1], t.position[2]} + n * 0.15f;
        uint32_t col = 0;
        float rad = 0.24f;
        switch (e.kind) {
            case 1: col = pack_rgba(245, 248, 255); rad = 0.22f; break; // ChuChu
            case 2: col = pack_rgba(255, 215, 48);  rad = 0.22f; break; // Golden ChuChu
            case 3: col = pack_rgba(255, 110, 195); rad = 0.22f; break; // Pink ChuChu
            case 4: col = pack_rgba(255, 142, 36);  rad = 0.28f; break; // KapuKapu
            case 5: col = pack_rgba(232, 46, 54);   rad = 0.34f; break; // Rocket
            case 6: col = pack_rgba(236, 62, 62);   rad = 0.32f; break; // Active Arrow
            case 13: case 14: col = pack_rgba(92, 42, 96); rad = 0.30f; break; // Hazard
            default: continue;
        }
        if (e.kind == 6) {
            Vec3 dirs[4] = {r, u, r * -1.0f, u * -1.0f};
            Vec3 fd = dirs[e.direction & 3];
            Vec3 sd = normalize(cross(n, fd));
            float sx[3], sy[3], sz[3];
            project(cam, pos + fd * rad, sx[0], sy[0], sz[0]);
            project(cam, pos - fd * rad - sd * (rad * 0.8f), sx[1], sy[1], sz[1]);
            project(cam, pos - fd * rad + sd * (rad * 0.8f), sx[2], sy[2], sz[2]);
            draw_tri(rgba, zbuf.data(), width, height,
                     sx[0], sy[0], sz[0] + 0.12f, sx[1], sy[1], sz[1] + 0.12f,
                     sx[2], sy[2], sz[2] + 0.12f, col);
        } else {
            Vec3 q[4] = {pos - u * rad - r * rad, pos + u * rad - r * rad,
                         pos + u * rad + r * rad, pos - u * rad + r * rad};
            draw_quad(rgba, zbuf.data(), width, height, cam, q, col, 0.12f);
        }
    }
    return true;
}

// ---------------- C API: Deterministic Movement Simulator ----------------

API CcrSim* ccr_sim_create(const void* board, size_t size) {
    Sections s{};
    if (!parse_ccr2(board, size, &s)) return nullptr;
    const auto* data = static_cast<const unsigned char*>(board);
    auto* sim = new CcrSim();
    sim->hdr = s.hdr;
    sim->tiles.resize(s.hdr.tile_count);
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i)
        sim->tiles[i] = read_at<Tile>(data, s.tiles_off, i);
    sim->fence_mask.assign(s.hdr.tile_count, 0);
    sim->bridge_next.assign(size_t(s.hdr.tile_count) * 4, -1);
    sim->rocket_cap.assign(s.hdr.tile_count, 0);
    sim->hazard_mask.assign(s.hdr.tile_count, 0);
    sim->arrows.assign(s.hdr.tile_count, {});

    for (uint32_t i = 0; i < s.hdr.fence_count; ++i) {
        Fence f = read_at<Fence>(data, s.fences_off, i);
        sim->add_fence(f.node_a, f.node_b);
    }
    for (uint32_t i = 0; i < s.hdr.bridge_count; ++i) {
        Bridge b = read_at<Bridge>(data, s.bridges_off, i);
        for (int32_t k = 0; k + 1 < b.count; ++k) {
            int32_t a = read_at<int32_t>(data, s.bnodes_off, uint32_t(b.start + k));
            int32_t c = read_at<int32_t>(data, s.bnodes_off, uint32_t(b.start + k + 1));
            Vec3 d{sim->tiles[c].position[0] - sim->tiles[a].position[0],
                   sim->tiles[c].position[1] - sim->tiles[a].position[1],
                   sim->tiles[c].position[2] - sim->tiles[a].position[2]};
            int32_t e_ac = exit_index_for_dir(sim->tiles, a, normalize(d));
            int32_t e_ca = exit_index_for_dir(sim->tiles, c, normalize(d * -1.0f));
            sim->bridge_next[a * 4 + e_ac] = c;
            sim->bridge_next[c * 4 + e_ca] = a;
        }
    }
    int32_t next_uid = 0;
    for (uint32_t i = 0; i < s.hdr.entity_count; ++i) {
        Entity e = read_at<Entity>(data, s.entities_off, i);
        if (e.node_id < 0 || e.node_id >= int32_t(s.hdr.tile_count)) continue;
        if (e.kind == 1 || e.kind == 2 || e.kind == 3) {
            sim->units.push_back({next_uid++, 0, e.node_id, e.node_id, e.direction & 3, 0});
        } else if (e.kind == 4) {
            sim->units.push_back({next_uid++, 1, e.node_id, e.node_id, e.direction & 3, 0});
        } else if (e.kind == 5) {
            sim->rocket_cap[e.node_id] = std::max(1, e.param0);
        } else if (e.kind == 6 && (e.flags & 1u)) {
            sim->arrows[e.node_id] = {e.direction & 3, 2};
        } else if (e.kind == 13 || (e.kind == 14 && (e.flags & (1u << 4)))) {
            sim->hazard_mask[e.node_id] = 1;
        } else if (e.kind == 15 && (e.flags & (1u << 4))) {
            int32_t nb = sim->tiles[e.node_id].exits[e.direction & 3];
            if (nb >= 0) sim->add_fence(e.node_id, nb);
        }
    }
    return sim;
}

API void ccr_sim_destroy(CcrSim* sim) { delete sim; }

API bool ccr_sim_place_arrow(CcrSim* sim, int32_t node_id, int32_t direction) {
    if (!sim || node_id < 0 || node_id >= int32_t(sim->tiles.size()) || direction < 0 || direction >= 4)
        return false;
    if (sim->tiles[node_id].type == 1 || sim->rocket_cap[node_id] > 0) return false;
    sim->arrows[node_id] = {direction, 2};
    ++sim->arrows_placed;
    return true;
}

API bool ccr_sim_step(CcrSim* sim, uint32_t turns) {
    if (!sim) return false;
    for (uint32_t i = 0; i < turns; ++i) sim->step_once();
    return true;
}

API uint32_t ccr_sim_unit_count(const CcrSim* sim) {
    return sim ? uint32_t(sim->units.size()) : 0;
}

API bool ccr_sim_unit(const CcrSim* sim, uint32_t index, SimUnit* out) {
    if (!sim || !out || index >= sim->units.size()) return false;
    *out = sim->units[index];
    return true;
}

API bool ccr_sim_status(const CcrSim* sim, SimStatus* out) {
    if (!sim || !out) return false;
    uint32_t active = 0;
    for (const auto& u : sim->units) if (u.state == 0) ++active;
    *out = {sim->tick, active, sim->rescued_chuchus, sim->dead_chuchus, sim->arrows_placed, sim->outcome};
    return true;
}
