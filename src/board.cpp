// Portable board reader, 3D framebuffer renderer, touch tile picker, and
// deterministic movement simulator shared by host tests and Android ARM64.
#include "board.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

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

struct WarpLink {
    int32_t target = -1;
    int32_t exit_dir = 0;
};

struct SpawnerState {
    int32_t node_id = -1;
    int32_t direction = 0;
    int32_t unit_type = 0; // 0 = ChuChu, 1 = KapuKapu
    int32_t remaining = 0;
    bool repeat = false;
    uint32_t next_tick = 1;
    uint32_t interval = 6;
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
    std::vector<WarpLink> teleports;
    std::vector<WarpLink> mouse_holes;
    std::vector<int32_t> springboards; // landing node id, -1 if none
    std::vector<int32_t> trampolines;  // landing node id, -1 if none
    std::vector<uint8_t> obstruction_mask; // 1=blocks ChuChu, 2=blocks KapuKapu
    std::vector<uint8_t> items;            // 1=Key, 2=Bonus
    std::vector<uint8_t> switches;         // 1=toggle switch on tile
    std::vector<int32_t> dyn_hazards;      // node ids of toggleable spikes
    std::vector<std::pair<int32_t, int32_t>> dyn_barriers; // (node, neighbor)
    bool toggle_state = false;
    std::vector<SpawnerState> spawners;
    std::vector<ArrowState> arrows;
    std::vector<SimUnit> units;
    int32_t next_unit_id = 0;
    uint32_t tick = 0;
    uint32_t rescued_chuchus = 0;
    uint32_t dead_chuchus = 0;
    uint32_t bonuses_total = 0;
    uint32_t bonuses_collected = 0;
    uint32_t keys_collected = 0;
    int32_t battle_score = 0;
    uint32_t arrows_placed = 0;
    uint32_t events = 0;
    int32_t outcome = 0;

    bool has_dyn_fence(int32_t a, int32_t b) const {
        if (!toggle_state || dyn_barriers.empty()) return false;
        for (const auto& p : dyn_barriers) {
            if ((p.first == a && p.second == b) || (p.first == b && p.second == a)) return true;
        }
        return false;
    }

    bool can_exit_for(int32_t node, int32_t exit_idx, int32_t unit_type) const {
        if (node < 0 || node >= int32_t(tiles.size()) || exit_idx < 0 || exit_idx >= 4) return false;
        if (fence_mask[node] & (1u << exit_idx)) return false;
        if (bridge_next[node * 4 + exit_idx] >= 0) return true;
        int32_t next = tiles[node].exits[exit_idx];
        if (next < 0 || next >= int32_t(tiles.size())) return false;
        if (has_dyn_fence(node, next)) return false;
        if (tiles[node].type == 1 || tiles[next].type == 1) return false;
        if (!obstruction_mask.empty()) {
            uint8_t om = obstruction_mask[next];
            if (unit_type == 0 && (om & 1u)) return false;
            if (unit_type == 1 && (om & 2u)) return false;
        }
        int32_t ramp = tiles[node].ramp;
        int32_t h = tiles[node].height;
        int32_t nh = tiles[next].height;
        if (ramp == -1) return nh <= h;
        if (ramp == exit_idx) return nh <= h + 1;
        return exit_idx == OPP[ramp] && nh <= h;
    }

    bool can_exit(int32_t node, int32_t exit_idx) const {
        return can_exit_for(node, exit_idx, 0);
    }

    bool is_hazard(int32_t node) const {
        if (node < 0 || node >= int32_t(hazard_mask.size())) return false;
        if (hazard_mask[node]) return true;
        if (toggle_state && !dyn_hazards.empty()) {
            for (int32_t hn : dyn_hazards) if (hn == node) return true;
        }
        return false;
    }

    int32_t choose_exit(int32_t node, int32_t incoming_exit, int32_t unit_type = 0) const {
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
        if (can_exit_for(node, fwd, unit_type)) return fwd;
        Vec3 fwd_dir = tile_exit_dir(tiles, node, fwd);
        Vec3 right_dir = normalize(cross(n, fwd_dir));
        int32_t right_e = exit_index_for_dir(tiles, node, right_dir);
        if (can_exit_for(node, right_e, unit_type)) return right_e;
        int32_t left_e = exit_index_for_dir(tiles, node, right_dir * -1.0f);
        if (can_exit_for(node, left_e, unit_type)) return left_e;
        if (can_exit_for(node, eff_inc, unit_type)) return eff_inc;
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
        uint32_t prev_rescued = rescued_chuchus;
        uint32_t prev_dead = dead_chuchus;
        int32_t prev_outcome = outcome;

        // 0. Process spawners (capped at 64 in Battle mode, 128 otherwise)
        if (!spawners.empty()) {
            size_t cap = hdr.mode == 2 ? 64 : 128;
            size_t active = 0;
            for (const auto& u : units) if (u.state == 0) ++active;
            for (auto& sp : spawners) {
                if (sp.node_id < 0 || sp.node_id >= int32_t(tiles.size())) continue;
                if (tick >= sp.next_tick && (sp.repeat || sp.remaining > 0)) {
                    if (active < cap) {
                        int32_t ut = sp.unit_type;
                        if (hdr.mode == 2 && sp.repeat && ((tick / sp.interval) % 5 == 4)) ut = 1;
                        units.push_back({next_unit_id++, ut, sp.node_id, sp.node_id, sp.direction & 3, 0});
                        ++active;
                    }
                    if (!sp.repeat && sp.remaining > 0) --sp.remaining;
                    sp.next_tick = tick + sp.interval;
                }
            }
        }

        // 1. Determine outgoing exit & target node for each active unit (deterministic turn step)
        for (auto& u : units) {
            if (u.state != 0) continue;
            int32_t cur = u.node_to;
            // Arrival interactions on `cur`
            if (rocket_cap[cur] > 0 && u.unit_type == 0) {
                u.state = 1;
                ++rescued_chuchus;
                ++battle_score;
                continue;
            }
            if (is_hazard(cur)) {
                u.state = 2;
                if (u.unit_type == 0) ++dead_chuchus;
                continue;
            }
            int32_t inc = (u.node_from == cur)
                              ? OPP[u.direction & 3]
                              : incoming_exit(cur, u.node_from, u.direction);
            // KapuKapu degrades arrow on arrival (after using its direction on this turn)
            bool kapu_hit_arrow = (u.unit_type == 1 && arrows[cur].direction >= 0 && arrows[cur].hp > 0);
            int32_t out_e = choose_exit(cur, inc, u.unit_type);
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
                if (u.unit_type == 0 && !items.empty() && items[next]) {
                    if (items[next] == 1) ++keys_collected;
                    else if (items[next] == 2) { ++bonuses_collected; battle_score += 10; }
                    items[next] = 0;
                    events |= 4u;
                }
                if (!switches.empty() && switches[next]) {
                    toggle_state = !toggle_state;
                    events |= 16u;
                }
                if (rocket_cap[next] > 0 && u.unit_type == 0) {
                    u.state = 1;
                    ++rescued_chuchus;
                    ++battle_score;
                } else if (is_hazard(next)) {
                    u.state = 2;
                    if (u.unit_type == 0) ++dead_chuchus;
                } else if (!teleports.empty() && teleports[next].target >= 0) {
                    int32_t tgt = teleports[next].target;
                    u.node_from = tgt;
                    u.node_to = tgt;
                    u.direction = teleports[next].exit_dir & 3;
                    events |= 16u;
                } else if (!mouse_holes.empty() && u.unit_type == 0 && mouse_holes[next].target >= 0) {
                    int32_t tgt = mouse_holes[next].target;
                    u.node_from = tgt;
                    u.node_to = tgt;
                    u.direction = mouse_holes[next].exit_dir & 3;
                    events |= 16u;
                } else if (!springboards.empty() && springboards[next] >= 0) {
                    int32_t tgt = springboards[next];
                    u.node_from = tgt;
                    u.node_to = tgt;
                    events |= 16u;
                } else if (!trampolines.empty() && trampolines[next] >= 0) {
                    int32_t tgt = trampolines[next];
                    u.node_from = tgt;
                    u.node_to = tgt;
                    events |= 16u;
                }
                if (u.state == 0 && rocket_cap[u.node_to] > 0 && u.unit_type == 0) {
                    u.state = 1;
                    ++rescued_chuchus;
                    ++battle_score;
                } else if (u.state == 0 && is_hazard(u.node_to)) {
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
        bool pending_spawn = false;
        for (const auto& sp : spawners) {
            if (sp.unit_type == 0 && (sp.repeat || sp.remaining > 0)) { pending_spawn = true; break; }
        }
        if (dead_chuchus > 0) outcome = -1;
        else if (remaining_chuchus == 0 && !pending_spawn && rescued_chuchus > 0) outcome = 1;

        if (rescued_chuchus > prev_rescued) events |= 4u;
        if (dead_chuchus > prev_dead) events |= 8u;
        if (outcome == 1 && prev_outcome != 1) events |= 32u;
        if (outcome == -1 && prev_outcome != -1) events |= 64u;
    }
};

// ---------------- C API: Readers ----------------

CCR_API bool ccr_board_info(const void* board, size_t size, BoardHeader* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s)) return false;
    *out = s.hdr;
    return true;
}

// Backward-compatible CCR1 + full CCR2 tile reader.
CCR_API bool ccr_tile(const void* board, size_t size, uint32_t index, Tile* out) {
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

CCR_API bool ccr_fence(const void* board, size_t size, uint32_t index, Fence* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.fence_count) return false;
    *out = read_at<Fence>(static_cast<const unsigned char*>(board), s.fences_off, index);
    return true;
}

CCR_API bool ccr_bridge(const void* board, size_t size, uint32_t index, Bridge* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.bridge_count) return false;
    *out = read_at<Bridge>(static_cast<const unsigned char*>(board), s.bridges_off, index);
    return true;
}

CCR_API bool ccr_bridge_node(const void* board, size_t size, uint32_t index, int32_t* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.bridge_node_count) return false;
    *out = read_at<int32_t>(static_cast<const unsigned char*>(board), s.bnodes_off, index);
    return true;
}

CCR_API bool ccr_entity(const void* board, size_t size, uint32_t index, Entity* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.entity_count) return false;
    *out = read_at<Entity>(static_cast<const unsigned char*>(board), s.entities_off, index);
    return true;
}

CCR_API bool ccr_spawn_item(const void* board, size_t size, uint32_t index, SpawnItem* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.spawn_count) return false;
    *out = read_at<SpawnItem>(static_cast<const unsigned char*>(board), s.spawns_off, index);
    return true;
}

CCR_API bool ccr_path_node(const void* board, size_t size, uint32_t index, int32_t* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.path_node_count) return false;
    *out = read_at<int32_t>(static_cast<const unsigned char*>(board), s.pnodes_off, index);
    return true;
}

CCR_API bool ccr_condition(const void* board, size_t size, uint32_t index, Condition* out) {
    Sections s{};
    if (!out || !parse_ccr2(board, size, &s) || index >= s.hdr.condition_count) return false;
    *out = read_at<Condition>(static_cast<const unsigned char*>(board), s.conds_off, index);
    return true;
}

// ---------------- C API: One-Board 3D Renderer & Touch Tile Picker ----------------

CCR_API bool ccr_project_tile(const void* board, size_t size, uint32_t width, uint32_t height,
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

CCR_API int32_t ccr_pick_tile(const void* board, size_t size, uint32_t width, uint32_t height,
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

CCR_API int32_t ccr_dir_for_screen_vector(const void* board, size_t size, uint32_t width, uint32_t height,
                                          float yaw, float pitch, float zoom, int32_t node_id,
                                          float dx, float dy) {
    Sections s{};
    if (width == 0 || height == 0 || !std::isfinite(dx) || !std::isfinite(dy) ||
        (dx * dx + dy * dy) < 1e-6f || !parse_ccr2(board, size, &s)) return -1;
    if (node_id < 0 || node_id >= int32_t(s.hdr.tile_count)) return -1;
    const auto* data = static_cast<const unsigned char*>(board);
    Camera cam = make_camera(data, s, width, height, yaw, pitch, zoom);
    std::vector<Tile> tiles(s.hdr.tile_count);
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i)
        tiles[i] = read_at<Tile>(data, s.tiles_off, i);
    // Screen X = +cam.right, screen Y (down) = -cam.up
    Vec3 world_dir = normalize(cam.right * dx - cam.up * dy);
    return exit_index_for_dir(tiles, node_id, world_dir);
}

static void draw_arrow_glyph(uint32_t* rgba, float* zbuf, uint32_t width, uint32_t height,
                             const Camera& cam, const std::vector<Tile>& tiles,
                             int32_t node_id, int32_t dir_idx, uint32_t col, float z_bias) {
    const Tile& t = tiles[node_id];
    Vec3 n, u, r;
    tile_basis(t, n, u, r);
    Vec3 pos = Vec3{t.position[0], t.position[1], t.position[2]} + n * 0.16f;
    Vec3 fd = tile_exit_dir(tiles, node_id, dir_idx & 3);
    Vec3 sd = normalize(cross(n, fd));
    float rad = 0.34f;
    float sx[3], sy[3], sz[3];
    project(cam, pos + fd * rad, sx[0], sy[0], sz[0]);
    project(cam, pos - fd * rad - sd * (rad * 0.8f), sx[1], sy[1], sz[1]);
    project(cam, pos - fd * rad + sd * (rad * 0.8f), sx[2], sy[2], sz[2]);
    draw_tri(rgba, zbuf, width, height,
             sx[0], sy[0], sz[0] + z_bias, sx[1], sy[1], sz[1] + z_bias,
             sx[2], sy[2], sz[2] + z_bias, col);
}

static void draw_diamond(uint32_t* rgba, float* zbuf, uint32_t width, uint32_t height,
                         const Camera& cam, Vec3 pos, Vec3 u, Vec3 r, float rad, uint32_t col, float z_bias) {
    Vec3 q[4] = {pos + u * rad, pos + r * rad, pos - u * rad, pos - r * rad};
    draw_quad(rgba, zbuf, width, height, cam, q, col, z_bias);
}

static void draw_chuchu_glyph(uint32_t* rgba, float* zbuf, uint32_t width, uint32_t height,
                              const Camera& cam, Vec3 pos, Vec3 u, Vec3 r, Vec3 n, uint32_t body_col, float z_bias) {
    float rad = 0.22f;
    Vec3 q[4] = {pos - u * rad - r * rad, pos + u * rad - r * rad, pos + u * rad + r * rad, pos - u * rad + r * rad};
    draw_quad(rgba, zbuf, width, height, cam, q, body_col, z_bias);
    // Blue ears
    float er = 0.11f;
    Vec3 e1 = pos + u * 0.19f - r * 0.18f + n * 0.02f;
    Vec3 e2 = pos + u * 0.19f + r * 0.18f + n * 0.02f;
    Vec3 q1[4] = {e1 - u * er - r * er, e1 + u * er - r * er, e1 + u * er + r * er, e1 - u * er + r * er};
    Vec3 q2[4] = {e2 - u * er - r * er, e2 + u * er - r * er, e2 + u * er + r * er, e2 - u * er + r * er};
    uint32_t ear = pack_rgba(32, 130, 245);
    draw_quad(rgba, zbuf, width, height, cam, q1, ear, z_bias + 0.02f);
    draw_quad(rgba, zbuf, width, height, cam, q2, ear, z_bias + 0.02f);
    // Dark eyes
    float ey = 0.045f;
    Vec3 p1 = pos + u * 0.02f - r * 0.08f + n * 0.04f;
    Vec3 p2 = pos + u * 0.02f + r * 0.08f + n * 0.04f;
    Vec3 d1[4] = {p1 - u * ey - r * ey, p1 + u * ey - r * ey, p1 + u * ey + r * ey, p1 - u * ey + r * ey};
    Vec3 d2[4] = {p2 - u * ey - r * ey, p2 + u * ey - r * ey, p2 + u * ey + r * ey, p2 - u * ey + r * ey};
    uint32_t eye = pack_rgba(20, 24, 48);
    draw_quad(rgba, zbuf, width, height, cam, d1, eye, z_bias + 0.04f);
    draw_quad(rgba, zbuf, width, height, cam, d2, eye, z_bias + 0.04f);
}

static void draw_kapu_glyph(uint32_t* rgba, float* zbuf, uint32_t width, uint32_t height,
                            const Camera& cam, Vec3 pos, Vec3 u, Vec3 r, Vec3 n, float z_bias) {
    float rad = 0.27f;
    Vec3 q[4] = {pos - u * rad - r * rad, pos + u * rad - r * rad, pos + u * rad + r * rad, pos - u * rad + r * rad};
    draw_quad(rgba, zbuf, width, height, cam, q, pack_rgba(255, 138, 28), z_bias);
    // Pointed cat ears
    float sx[3], sy[3], sz[3];
    for (int side : {-1, 1}) {
        Vec3 b = pos + u * 0.20f + r * (0.18f * side) + n * 0.02f;
        project(cam, b + u * 0.16f, sx[0], sy[0], sz[0]);
        project(cam, b - r * 0.09f, sx[1], sy[1], sz[1]);
        project(cam, b + r * 0.09f, sx[2], sy[2], sz[2]);
        draw_tri(rgba, zbuf, width, height, sx[0], sy[0], sz[0] + z_bias + 0.02f,
                 sx[1], sy[1], sz[1] + z_bias + 0.02f, sx[2], sy[2], sz[2] + z_bias + 0.02f, pack_rgba(232, 68, 24));
    }
    float ey = 0.055f;
    Vec3 p1 = pos + u * 0.02f - r * 0.10f + n * 0.04f;
    Vec3 p2 = pos + u * 0.02f + r * 0.10f + n * 0.04f;
    Vec3 d1[4] = {p1 - u * ey - r * ey, p1 + u * ey - r * ey, p1 + u * ey + r * ey, p1 - u * ey + r * ey};
    Vec3 d2[4] = {p2 - u * ey - r * ey, p2 + u * ey - r * ey, p2 + u * ey + r * ey, p2 - u * ey + r * ey};
    draw_quad(rgba, zbuf, width, height, cam, d1, pack_rgba(255, 240, 80), z_bias + 0.04f);
    draw_quad(rgba, zbuf, width, height, cam, d2, pack_rgba(255, 240, 80), z_bias + 0.04f);
}

static void draw_rocket_glyph(uint32_t* rgba, float* zbuf, uint32_t width, uint32_t height,
                              const Camera& cam, Vec3 pos, Vec3 u, Vec3 r, Vec3 n, float z_bias) {
    // Fins + red body + white nose
    float sx[3], sy[3], sz[3];
    project(cam, pos + u * 0.44f + n * 0.10f, sx[0], sy[0], sz[0]);
    project(cam, pos - u * 0.30f - r * 0.36f, sx[1], sy[1], sz[1]);
    project(cam, pos - u * 0.30f + r * 0.36f, sx[2], sy[2], sz[2]);
    draw_tri(rgba, zbuf, width, height, sx[0], sy[0], sz[0] + z_bias,
             sx[1], sy[1], sz[1] + z_bias, sx[2], sy[2], sz[2] + z_bias, pack_rgba(220, 42, 48));
    float rad = 0.24f;
    Vec3 q[4] = {pos - u * rad - r * 0.19f, pos + u * 0.16f - r * 0.19f,
                 pos + u * 0.16f + r * 0.19f, pos - u * rad + r * 0.19f};
    draw_quad(rgba, zbuf, width, height, cam, q, pack_rgba(245, 248, 255), z_bias + 0.02f);
    project(cam, pos + u * 0.46f + n * 0.12f, sx[0], sy[0], sz[0]);
    project(cam, pos + u * 0.12f - r * 0.22f, sx[1], sy[1], sz[1]);
    project(cam, pos + u * 0.12f + r * 0.22f, sx[2], sy[2], sz[2]);
    draw_tri(rgba, zbuf, width, height, sx[0], sy[0], sz[0] + z_bias + 0.04f,
             sx[1], sy[1], sz[1] + z_bias + 0.04f, sx[2], sy[2], sz[2] + z_bias + 0.04f, pack_rgba(242, 54, 62));
}

static bool render_impl(const CcrSim* sim, const void* board, size_t size, uint32_t* rgba,
                        uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                        int32_t selected_tile, int32_t preview_dir, float interp) {
    Sections s{};
    if (!rgba || width == 0 || height == 0 || width > 4096 || height > 4096 ||
        !parse_ccr2(board, size, &s)) return false;
    const auto* data = static_cast<const unsigned char*>(board);
    Camera cam = make_camera(data, s, width, height, yaw, pitch, zoom);
    std::vector<float> zbuf(size_t(width) * height, -1e30f);

    // Space gradient background + deterministic starfield
    for (uint32_t y = 0; y < height; ++y) {
        float t = float(y) / float(std::max<uint32_t>(1, height - 1));
        uint32_t bg = pack_rgba(uint8_t(14 + 16 * t), uint8_t(18 + 6 * t), uint8_t(44 + 24 * t));
        std::fill_n(rgba + size_t(y) * width, width, bg);
    }
    uint32_t rng = 0x12345678u;
    uint32_t star_count = std::min<uint32_t>(160, (width * height) / 2400);
    for (uint32_t i = 0; i < star_count; ++i) {
        rng = rng * 1664525u + 1013904223u;
        uint32_t sx = rng % width;
        rng = rng * 1664525u + 1013904223u;
        uint32_t sy = rng % height;
        uint8_t br = uint8_t(150 + (rng & 105));
        rgba[size_t(sy) * width + sx] = pack_rgba(br, br, 255);
    }

    std::vector<Tile> tiles(s.hdr.tile_count);
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i)
        tiles[i] = read_at<Tile>(data, s.tiles_off, i);

    // 1. Tiles
    for (uint32_t i = 0; i < s.hdr.tile_count; ++i) {
        const Tile& t = tiles[i];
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
            const Tile& t0 = tiles[uint32_t(id0)];
            const Tile& t1 = tiles[uint32_t(id1)];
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
        const Tile& ta = tiles[uint32_t(f.node_a)];
        const Tile& tb = tiles[uint32_t(f.node_b)];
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

    // 4. Static props (Rockets, Hazards, Pads, Items) + Entities if no live sim
    for (uint32_t ei = 0; ei < s.hdr.entity_count; ++ei) {
        Entity e = read_at<Entity>(data, s.entities_off, ei);
        if (e.node_id < 0 || e.node_id >= int32_t(s.hdr.tile_count)) continue;
        if (sim && (e.kind == 1 || e.kind == 2 || e.kind == 3 || e.kind == 4 || e.kind == 6)) continue;
        if (sim && (e.kind == 24 || e.kind == 25 || e.kind == 26) && !sim->items.empty() && sim->items[uint32_t(e.node_id)] == 0) continue;
        if (e.kind == 6 && !(e.flags & 1u)) continue; // skip inactive solution hint arrows
        if (e.kind == 6) {
            draw_arrow_glyph(rgba, zbuf.data(), width, height, cam, tiles, e.node_id, e.direction, pack_rgba(236, 62, 62), 0.12f);
            continue;
        }
        const Tile& t = tiles[uint32_t(e.node_id)];
        Vec3 n, u, r;
        tile_basis(t, n, u, r);
        Vec3 pos = Vec3{t.position[0], t.position[1], t.position[2]} + n * 0.15f;
        switch (e.kind) {
            case 1: draw_chuchu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, pack_rgba(245, 248, 255), 0.16f); break;
            case 2: draw_chuchu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, pack_rgba(255, 215, 48), 0.16f); break;
            case 3: draw_chuchu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, pack_rgba(255, 110, 195), 0.16f); break;
            case 4: draw_kapu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, 0.16f); break;
            case 5: draw_rocket_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, 0.14f); break;
            case 24: draw_diamond(rgba, zbuf.data(), width, height, cam, pos, u, r, 0.24f, pack_rgba(255, 224, 56), 0.14f); break;
            case 25: case 26: draw_diamond(rgba, zbuf.data(), width, height, cam, pos, u, r, 0.22f, pack_rgba(255, 196, 36), 0.14f); break;
            default: {
                uint32_t col = 0;
                float rad = 0.28f;
                if (e.kind == 7 || e.kind == 8) col = pack_rgba(90, 140, 210);
                else if (e.kind == 9) col = pack_rgba(170, 90, 255);
                else if (e.kind == 10) col = pack_rgba(56, 224, 210);
                else if (e.kind == 11) col = pack_rgba(110, 232, 82);
                else if (e.kind == 12) col = pack_rgba(72, 240, 180);
                else if (e.kind == 13 || e.kind == 14) col = (sim && sim->is_hazard(e.node_id)) ? pack_rgba(195, 58, 92) : pack_rgba(92, 42, 96);
                else if (e.kind == 16) col = pack_rgba(52, 58, 78);
                else if (e.kind == 17) col = pack_rgba(130, 110, 175);
                else if (e.kind >= 18 && e.kind <= 23) col = (sim && sim->toggle_state) ? pack_rgba(72, 220, 120) : pack_rgba(240, 176, 52);
                else continue;
                Vec3 q[4] = {pos - u * rad - r * rad, pos + u * rad - r * rad,
                             pos + u * rad + r * rad, pos - u * rad + r * rad};
                draw_quad(rgba, zbuf.data(), width, height, cam, q, col, 0.10f);
                break;
            }
        }
    }

    // 5. Live simulation arrows and smoothly interpolated active units
    if (sim) {
        size_t n_tiles = std::min(sim->arrows.size(), tiles.size());
        for (size_t i = 0; i < n_tiles; ++i) {
            if (sim->arrows[i].direction >= 0 && sim->arrows[i].hp > 0) {
                uint32_t col = sim->arrows[i].hp >= 2 ? pack_rgba(236, 62, 62) : pack_rgba(255, 165, 64);
                draw_arrow_glyph(rgba, zbuf.data(), width, height, cam, tiles, int32_t(i), sim->arrows[i].direction, col, 0.12f);
            }
        }
        float alpha = std::clamp(std::isfinite(interp) ? interp : 1.0f, 0.0f, 1.0f);
        for (const auto& un : sim->units) {
            if (un.state != 0 || un.node_to < 0 || un.node_to >= int32_t(tiles.size())) continue;
            int32_t nf = (un.node_from >= 0 && un.node_from < int32_t(tiles.size())) ? un.node_from : un.node_to;
            const Tile& tf = tiles[uint32_t(nf)];
            const Tile& tt = tiles[uint32_t(un.node_to)];
            Vec3 pf{tf.position[0], tf.position[1], tf.position[2]};
            Vec3 pt{tt.position[0], tt.position[1], tt.position[2]};
            Vec3 n, u, r;
            tile_basis(tt, n, u, r);
            Vec3 pos = (pf * (1.0f - alpha) + pt * alpha) + n * 0.20f;
            if (un.unit_type == 1) draw_kapu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, 0.18f);
            else draw_chuchu_glyph(rgba, zbuf.data(), width, height, cam, pos, u, r, n, pack_rgba(245, 248, 255), 0.18f);
        }
    }

    // 6. Optional swipe preview arrow
    if (selected_tile >= 0 && selected_tile < int32_t(tiles.size()) && preview_dir >= 0 && preview_dir < 4) {
        draw_arrow_glyph(rgba, zbuf.data(), width, height, cam, tiles, selected_tile, preview_dir, pack_rgba(255, 232, 64), 0.22f);
    }
    return true;
}

CCR_API bool ccr_render_board(const void* board, size_t size, uint32_t* rgba,
                              uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                              int32_t selected_tile) {
    return render_impl(nullptr, board, size, rgba, width, height, yaw, pitch, zoom, selected_tile, -1, 1.0f);
}

CCR_API bool ccr_sim_render(const CcrSim* sim, const void* board, size_t size, uint32_t* rgba,
                            uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                            int32_t selected_tile, int32_t preview_dir) {
    return sim && render_impl(sim, board, size, rgba, width, height, yaw, pitch, zoom, selected_tile, preview_dir, 1.0f);
}

CCR_API bool ccr_sim_render_ex(const CcrSim* sim, const void* board, size_t size, uint32_t* rgba,
                               uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                               int32_t selected_tile, int32_t preview_dir, float interp) {
    return sim && render_impl(sim, board, size, rgba, width, height, yaw, pitch, zoom, selected_tile, preview_dir, interp);
}

// ---------------- C API: Deterministic Movement Simulator ----------------

CCR_API CcrSim* ccr_sim_create(const void* board, size_t size) {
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
    sim->teleports.assign(s.hdr.tile_count, {});
    sim->mouse_holes.assign(s.hdr.tile_count, {});
    sim->springboards.assign(s.hdr.tile_count, -1);
    sim->trampolines.assign(s.hdr.tile_count, -1);
    sim->obstruction_mask.assign(s.hdr.tile_count, 0);
    sim->items.assign(s.hdr.tile_count, 0);
    sim->switches.assign(s.hdr.tile_count, 0);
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
        } else if (e.kind == 7) { // Spawner
            for (int32_t k = 0; k < e.extra_count; ++k) {
                SpawnItem sp = read_at<SpawnItem>(data, s.spawns_off, uint32_t(e.extra_start + k));
                int32_t ut = (sp.unit_type == 3 || sp.unit_type == 4) ? 1 : 0;
                uint32_t start_t = uint32_t(std::max(1.0f, std::round(sp.start_time * 4.0f)));
                int32_t cnt = sp.count > 0 ? sp.count : 1;
                sim->spawners.push_back({e.node_id, e.direction & 3, ut, cnt, (sp.flags & 1) != 0, start_t, 6});
            }
        } else if (e.kind == 8 && s.hdr.mode == 2) { // BattleSpawner
            sim->spawners.push_back({e.node_id, e.direction & 3, 0, 1, true, 1, 6});
        } else if (e.kind == 9) { // Teleport
            if (e.target_node >= 0 && e.target_node < int32_t(s.hdr.tile_count))
                sim->teleports[e.node_id] = {e.target_node, e.param1 & 3};
        } else if (e.kind == 10) { // MouseHole
            if (e.target_node >= 0 && e.target_node < int32_t(s.hdr.tile_count))
                sim->mouse_holes[e.node_id] = {e.target_node, e.param1 & 3};
        } else if (e.kind == 11) { // Springboard
            if (e.extra_count > 0 && uint64_t(e.extra_start) + uint64_t(e.extra_count) <= s.hdr.path_node_count) {
                int32_t landing = read_at<int32_t>(data, s.pnodes_off, uint32_t(e.extra_start + e.extra_count - 1));
                if (landing >= 0 && landing < int32_t(s.hdr.tile_count))
                    sim->springboards[e.node_id] = landing;
            }
        } else if (e.kind == 12) { // Trampoline
            if (e.extra_count > 0 && uint64_t(e.extra_start) + uint64_t(e.extra_count) <= s.hdr.path_node_count) {
                int32_t landing = read_at<int32_t>(data, s.pnodes_off, uint32_t(e.extra_start + e.extra_count - 1));
                if (landing >= 0 && landing < int32_t(s.hdr.tile_count))
                    sim->trampolines[e.node_id] = landing;
            }
        } else if (e.kind == 13) {
            sim->hazard_mask[e.node_id] = 1;
        } else if (e.kind == 14) {
            if (e.flags & (1u << 4)) sim->hazard_mask[e.node_id] = 1;
            else if (!(e.flags & (1u << 9))) sim->dyn_hazards.push_back(e.node_id);
        } else if (e.kind == 15) {
            int32_t nb = sim->tiles[e.node_id].exits[e.direction & 3];
            if (nb >= 0) {
                if (e.flags & (1u << 4)) sim->add_fence(e.node_id, nb);
                else sim->dyn_barriers.emplace_back(e.node_id, nb);
            }
        } else if (e.kind == 16) { // Obstruction (param0: 0/all->3, 1->ChuChu, 2->KapuKapu)
            sim->obstruction_mask[e.node_id] |= uint8_t(e.param0 == 1 ? 1u : (e.param0 == 2 ? 2u : 3u));
        } else if (e.kind >= 18 && e.kind <= 23) {
            sim->switches[e.node_id] = 1;
        } else if (e.kind == 24) {
            sim->items[e.node_id] = 1;
        } else if (e.kind == 25 || e.kind == 26) {
            sim->items[e.node_id] = 2;
            ++sim->bonuses_total;
        }
    }
    sim->next_unit_id = next_uid;
    return sim;
}

CCR_API void ccr_sim_destroy(CcrSim* sim) { delete sim; }

CCR_API bool ccr_sim_reset(CcrSim* sim, const void* board, size_t size, bool clear_arrows) {
    if (!sim) return false;
    CcrSim* fresh = ccr_sim_create(board, size);
    if (!fresh) return false;
    if (!clear_arrows && sim->arrows.size() == fresh->arrows.size()) {
        uint32_t placed = 0;
        for (size_t i = 0; i < sim->arrows.size(); ++i) {
            if (sim->arrows[i].direction >= 0 && sim->tiles[i].type != 1 && fresh->rocket_cap[i] <= 0) {
                fresh->arrows[i] = {sim->arrows[i].direction, 2};
                ++placed;
            }
        }
        fresh->arrows_placed = placed;
    }
    *sim = std::move(*fresh);
    delete fresh;
    return true;
}

CCR_API bool ccr_sim_place_arrow(CcrSim* sim, int32_t node_id, int32_t direction) {
    if (!sim || node_id < 0 || node_id >= int32_t(sim->tiles.size()) || direction < 0 || direction >= 4)
        return false;
    if (sim->tiles[node_id].type == 1 || sim->rocket_cap[node_id] > 0) return false;
    if (sim->arrows[node_id].direction < 0) ++sim->arrows_placed;
    sim->arrows[node_id] = {direction, 2};
    sim->events |= 1u;
    return true;
}

CCR_API bool ccr_sim_remove_arrow(CcrSim* sim, int32_t node_id) {
    if (!sim || node_id < 0 || node_id >= int32_t(sim->tiles.size())) return false;
    if (sim->arrows[node_id].direction < 0 || sim->arrows[node_id].hp <= 0) return false;
    sim->arrows[node_id] = {-1, 0};
    if (sim->arrows_placed > 0) --sim->arrows_placed;
    sim->events |= 2u;
    return true;
}

CCR_API int32_t ccr_sim_has_arrow(const CcrSim* sim, int32_t node_id) {
    if (!sim || node_id < 0 || node_id >= int32_t(sim->tiles.size())) return -1;
    if (sim->arrows[node_id].hp <= 0) return -1;
    return sim->arrows[node_id].direction;
}

CCR_API bool ccr_sim_step(CcrSim* sim, uint32_t turns) {
    if (!sim) return false;
    for (uint32_t i = 0; i < turns; ++i) sim->step_once();
    return true;
}

CCR_API uint32_t ccr_sim_unit_count(const CcrSim* sim) {
    return sim ? uint32_t(sim->units.size()) : 0;
}

CCR_API bool ccr_sim_unit(const CcrSim* sim, uint32_t index, SimUnit* out) {
    if (!sim || !out || index >= sim->units.size()) return false;
    *out = sim->units[index];
    return true;
}

CCR_API bool ccr_sim_status(const CcrSim* sim, SimStatus* out) {
    if (!sim || !out) return false;
    uint32_t active = 0;
    for (const auto& u : sim->units) if (u.state == 0) ++active;
    *out = {sim->tick, active, sim->rescued_chuchus, sim->dead_chuchus, sim->arrows_placed, sim->outcome};
    return true;
}

CCR_API bool ccr_sim_extra_status(const CcrSim* sim, SimExtraStatus* out) {
    if (!sim || !out) return false;
    int32_t budget = 0;
    for (int i = 0; i < 5; ++i) if (sim->hdr.arrows[i] > 0) budget += sim->hdr.arrows[i];
    int32_t stars = 0;
    if (sim->outcome == 1) {
        stars = 1;
        bool half_bonus = sim->bonuses_total == 0
                              ? (budget <= 0 || int32_t(sim->arrows_placed) <= std::max(1, budget))
                              : (sim->bonuses_collected * 2 >= sim->bonuses_total);
        if (half_bonus) stars = 2;
        if (sim->bonuses_collected == sim->bonuses_total && (budget <= 0 || int32_t(sim->arrows_placed) <= budget))
            stars = 3;
    }
    *out = {sim->hdr.mode, stars, sim->bonuses_collected, sim->bonuses_total, sim->keys_collected, budget, sim->battle_score};
    return true;
}

CCR_API uint32_t ccr_sim_consume_events(CcrSim* sim) {
    if (!sim) return 0;
    uint32_t ev = sim->events;
    sim->events = 0;
    return ev;
}

CCR_API uint32_t ccr_audio_synth(uint32_t event_mask, int16_t* pcm_out, uint32_t max_frames, uint32_t sample_rate) {
    if (!event_mask || !pcm_out || max_frames == 0 || sample_rate < 8000 || sample_rate > 96000) return 0;
    float dur = 0.08f, f0 = 520.0f, f1 = 740.0f, amp = 0.30f;
    if (event_mask & 32u)      { dur = 0.25f; f0 = 523.25f; f1 = 1046.5f; amp = 0.36f; } // win chime
    else if (event_mask & 64u) { dur = 0.25f; f0 = 260.0f;  f1 = 130.0f;  amp = 0.36f; } // fail buzz
    else if (event_mask & 8u)  { dur = 0.16f; f0 = 320.0f;  f1 = 150.0f;  amp = 0.30f; } // dead
    else if (event_mask & 4u)  { dur = 0.14f; f0 = 660.0f;  f1 = 990.0f;  amp = 0.30f; } // rescue
    else if (event_mask & 16u) { dur = 0.12f; f0 = 360.0f;  f1 = 880.0f;  amp = 0.28f; } // warp/launch
    else if (event_mask & 2u)  { dur = 0.06f; f0 = 420.0f;  f1 = 280.0f;  amp = 0.24f; } // remove
    else if (event_mask & 1u)  { dur = 0.06f; f0 = 500.0f;  f1 = 700.0f;  amp = 0.24f; } // place

    uint32_t frames = std::min(max_frames, uint32_t(sample_rate * dur));
    double phase = 0.0;
    constexpr double kTwoPi = 6.28318530717958647692;
    for (uint32_t i = 0; i < frames; ++i) {
        float t = float(i) / float(std::max<uint32_t>(1, frames - 1));
        float freq = f0 + (f1 - f0) * t;
        float env = (1.0f - t) * std::min(1.0f, t * 20.0f);
        double s = std::sin(phase);
        if (event_mask & (64u | 8u)) s = s * 0.65 + (s >= 0.0 ? 0.35 : -0.35);
        int32_t sample = int32_t(s * env * amp * 32767.0);
        pcm_out[i] = int16_t(std::clamp(sample, -32767, 32767));
        phase += kTwoPi * freq / sample_rate;
    }
    return frames;
}
