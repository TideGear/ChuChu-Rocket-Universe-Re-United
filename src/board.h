#pragma once
// Shared C ABI for the portable board reader, 3D framebuffer renderer,
// touch/desktop camera & input controller, and deterministic movement simulator.
// Compiled identically for Windows host tests/tools, Linux/macOS, and Android ARM64.
#include <cstddef>
#include <cstdint>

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

struct SimExtraStatus {
    uint32_t mode;
    int32_t stars;       // 0..3 when outcome==1, else 0
    uint32_t bonuses_collected;
    uint32_t bonuses_total;
    uint32_t keys_collected;
    int32_t arrow_budget; // sum of hdr.arrows[0..4] (0 if unlimited)
    int32_t battle_score;
};
static_assert(sizeof(SimExtraStatus) == 28);

struct CcrTouchPoint {
    int32_t id;
    float x, y;
    int32_t phase;       // 0=Began, 1=Moved, 2=Stationary, 3=Ended, 4=Cancelled
    float pressure;
};
static_assert(sizeof(CcrTouchPoint) == 20);

struct CcrInputAction {
    int32_t kind;        // 0=None, 1=PlaceArrow, 2=RemoveArrow, 3=Back
    int32_t node_id;
    int32_t exit_dir;
    float dx, dy;
};
static_assert(sizeof(CcrInputAction) == 20);

struct CcrInputState {
    float yaw, pitch, zoom;
    int32_t selected_tile;
    int32_t preview_dir;
    uint8_t dragging_camera;
    uint8_t swiping_tile;
    uint8_t reserved[2];
};
static_assert(sizeof(CcrInputState) == 24);

struct CcrSim;
struct CcrInput;

#if defined(_WIN32)
#define CCR_API extern "C" __declspec(dllexport)
#else
#define CCR_API extern "C" __attribute__((visibility("default")))
#endif

// Board reader
CCR_API bool ccr_board_info(const void* board, size_t size, BoardHeader* out);
CCR_API bool ccr_tile(const void* board, size_t size, uint32_t index, Tile* out);
CCR_API bool ccr_fence(const void* board, size_t size, uint32_t index, Fence* out);
CCR_API bool ccr_bridge(const void* board, size_t size, uint32_t index, Bridge* out);
CCR_API bool ccr_bridge_node(const void* board, size_t size, uint32_t index, int32_t* out);
CCR_API bool ccr_entity(const void* board, size_t size, uint32_t index, Entity* out);
CCR_API bool ccr_spawn_item(const void* board, size_t size, uint32_t index, SpawnItem* out);
CCR_API bool ccr_path_node(const void* board, size_t size, uint32_t index, int32_t* out);
CCR_API bool ccr_condition(const void* board, size_t size, uint32_t index, Condition* out);

// Camera projection, picking, direction mapping, and 3D software renderer
CCR_API bool ccr_project_tile(const void* board, size_t size, uint32_t width, uint32_t height,
                              float yaw, float pitch, float zoom, uint32_t tile_index,
                              float* out_x, float* out_y);
CCR_API int32_t ccr_pick_tile(const void* board, size_t size, uint32_t width, uint32_t height,
                              float touch_x, float touch_y, float yaw, float pitch, float zoom);
CCR_API int32_t ccr_dir_for_screen_vector(const void* board, size_t size, uint32_t width, uint32_t height,
                                          float yaw, float pitch, float zoom, int32_t node_id,
                                          float dx, float dy);
CCR_API bool ccr_render_board(const void* board, size_t size, uint32_t* rgba,
                              uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                              int32_t selected_tile);
CCR_API bool ccr_sim_render(const CcrSim* sim, const void* board, size_t size, uint32_t* rgba,
                            uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                            int32_t selected_tile, int32_t preview_dir);
CCR_API bool ccr_sim_render_ex(const CcrSim* sim, const void* board, size_t size, uint32_t* rgba,
                               uint32_t width, uint32_t height, float yaw, float pitch, float zoom,
                               int32_t selected_tile, int32_t preview_dir, float interp);

// Deterministic movement simulator
CCR_API CcrSim* ccr_sim_create(const void* board, size_t size);
CCR_API void ccr_sim_destroy(CcrSim* sim);
CCR_API bool ccr_sim_reset(CcrSim* sim, const void* board, size_t size, bool clear_arrows);
CCR_API bool ccr_sim_place_arrow(CcrSim* sim, int32_t node_id, int32_t direction);
CCR_API bool ccr_sim_remove_arrow(CcrSim* sim, int32_t node_id);
CCR_API int32_t ccr_sim_has_arrow(const CcrSim* sim, int32_t node_id);
CCR_API bool ccr_sim_step(CcrSim* sim, uint32_t turns);
CCR_API uint32_t ccr_sim_unit_count(const CcrSim* sim);
CCR_API bool ccr_sim_unit(const CcrSim* sim, uint32_t index, SimUnit* out);
CCR_API bool ccr_sim_status(const CcrSim* sim, SimStatus* out);
CCR_API bool ccr_sim_extra_status(const CcrSim* sim, SimExtraStatus* out);
// Event bitmask: 1=place, 2=remove, 4=rescue, 8=dead, 16=warp/launch, 32=win, 64=fail
CCR_API uint32_t ccr_sim_consume_events(CcrSim* sim);
CCR_API uint32_t ccr_audio_synth(uint32_t event_mask, int16_t* pcm_out, uint32_t max_frames, uint32_t sample_rate);

// Portable iOS-style touch & desktop camera controller
CCR_API CcrInput* ccr_input_create(float width, float height, float dpi);
CCR_API void ccr_input_destroy(CcrInput* in);
CCR_API void ccr_input_resize(CcrInput* in, float width, float height, float dpi);
CCR_API void ccr_input_reset(CcrInput* in);
CCR_API bool ccr_input_touch(CcrInput* in, const void* board, size_t size,
                             const CcrTouchPoint* pts, uint32_t count, float dt,
                             CcrInputAction* out_action);
CCR_API bool ccr_input_desktop(CcrInput* in, float cam_x, float cam_y, float zoom_delta, float dt);
CCR_API bool ccr_input_back(CcrInput* in, CcrInputAction* out_action);
CCR_API bool ccr_input_state(const CcrInput* in, CcrInputState* out);
