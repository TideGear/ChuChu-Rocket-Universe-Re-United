"""Exercise the portable Android board reader, 3D renderer, touch picker, and movement simulator on host."""
import ctypes as c
from pathlib import Path
import shutil
import struct
import subprocess
import zipfile

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "work"
DLL = WORK / "t/board.dll"
DLL.parent.mkdir(parents=True, exist_ok=True)
COMPILER = next((WORK / "llvm").glob("*/bin/clang++.exe"))

# 1. Compile src/board.cpp + src/touch.cpp + src/portable_lan.cpp for Windows host (same sources compiled for ARM64 Android in libccrboard.so)
subprocess.run([COMPILER, "-std=c++20", "-shared", "-O2", "-static",
                ROOT / "src/board.cpp", ROOT / "src/touch.cpp", ROOT / "src/portable_lan.cpp",
                "-lws2_32", "-o", DLL], check=True)
lib = c.CDLL(str(DLL))


class BoardHeader(c.Structure):
    _fields_ = [
        ("magic", c.c_char * 4),
        ("tile_count", c.c_uint32), ("fence_count", c.c_uint32),
        ("bridge_count", c.c_uint32), ("bridge_node_count", c.c_uint32),
        ("entity_count", c.c_uint32), ("spawn_count", c.c_uint32),
        ("path_node_count", c.c_uint32), ("condition_count", c.c_uint32),
        ("mode", c.c_uint32),
        ("arrows", c.c_int32 * 5),
        ("level_time_sec", c.c_int32), ("score_2star", c.c_int32), ("score_3star", c.c_int32),
        ("seed", c.c_int32), ("camera_flags", c.c_int32),
        ("camera_pos", c.c_float * 3),
    ]


class Tile(c.Structure):
    _fields_ = [
        ("position", c.c_float * 3), ("normal", c.c_float * 3), ("direction", c.c_float * 3),
        ("exits", c.c_int32 * 4), ("height", c.c_int32), ("ramp", c.c_int32),
        ("type", c.c_int32), ("variant", c.c_int32),
    ]


class Fence(c.Structure):
    _fields_ = [("node_a", c.c_int32), ("node_b", c.c_int32), ("type", c.c_int32)]


class Bridge(c.Structure):
    _fields_ = [("start", c.c_int32), ("count", c.c_int32), ("type", c.c_int32)]


class Entity(c.Structure):
    _fields_ = [
        ("kind", c.c_uint16), ("flags", c.c_uint16),
        ("node_id", c.c_int32), ("direction", c.c_int32), ("target_node", c.c_int32),
        ("param0", c.c_int32), ("param1", c.c_int32),
        ("extra_start", c.c_int32), ("extra_count", c.c_int32),
        ("radius", c.c_float),
    ]


class SpawnItem(c.Structure):
    _fields_ = [("unit_type", c.c_int32), ("count", c.c_int32), ("flags", c.c_int32), ("start_time", c.c_float)]


class Condition(c.Structure):
    _fields_ = [
        ("tier", c.c_uint8), ("condition_type", c.c_uint8), ("unit_type", c.c_uint8),
        ("item_type", c.c_uint8), ("negative_unit_type", c.c_uint8), ("invert", c.c_uint8),
        ("reserved", c.c_uint16), ("count", c.c_int32), ("percentage_loss", c.c_int32),
        ("msg1", c.c_int32), ("msg2", c.c_int32), ("msg_eval", c.c_int32),
    ]


class SimUnit(c.Structure):
    _fields_ = [
        ("id", c.c_int32), ("unit_type", c.c_int32), ("node_from", c.c_int32),
        ("node_to", c.c_int32), ("direction", c.c_int32), ("state", c.c_int32),
    ]


class SimStatus(c.Structure):
    _fields_ = [
        ("tick", c.c_uint32), ("active_units", c.c_uint32), ("rescued_chuchus", c.c_uint32),
        ("dead_chuchus", c.c_uint32), ("arrows_placed", c.c_uint32), ("outcome", c.c_int32),
    ]


assert c.sizeof(BoardHeader) == 92 and c.sizeof(Tile) == 68 and c.sizeof(Entity) == 36 and c.sizeof(Condition) == 28

lib.ccr_board_info.argtypes = [c.c_void_p, c.c_size_t, c.POINTER(BoardHeader)]
lib.ccr_board_info.restype = c.c_bool
lib.ccr_tile.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Tile)]
lib.ccr_tile.restype = c.c_bool
lib.ccr_fence.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Fence)]
lib.ccr_fence.restype = c.c_bool
lib.ccr_bridge.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Bridge)]
lib.ccr_bridge.restype = c.c_bool
lib.ccr_bridge_node.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(c.c_int32)]
lib.ccr_bridge_node.restype = c.c_bool
lib.ccr_entity.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Entity)]
lib.ccr_entity.restype = c.c_bool
lib.ccr_spawn_item.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(SpawnItem)]
lib.ccr_spawn_item.restype = c.c_bool
lib.ccr_path_node.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(c.c_int32)]
lib.ccr_path_node.restype = c.c_bool
lib.ccr_condition.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Condition)]
lib.ccr_condition.restype = c.c_bool
lib.ccr_project_tile.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.c_uint32,
                                 c.c_float, c.c_float, c.c_float, c.c_uint32,
                                 c.POINTER(c.c_float), c.POINTER(c.c_float)]
lib.ccr_project_tile.restype = c.c_bool
lib.ccr_pick_tile.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.c_uint32,
                              c.c_float, c.c_float, c.c_float, c.c_float, c.c_float]
lib.ccr_pick_tile.restype = c.c_int32
lib.ccr_render_board.argtypes = [c.c_void_p, c.c_size_t, c.c_void_p, c.c_uint32, c.c_uint32,
                                 c.c_float, c.c_float, c.c_float, c.c_int32]
lib.ccr_render_board.restype = c.c_bool
lib.ccr_sim_create.argtypes = [c.c_void_p, c.c_size_t]
lib.ccr_sim_create.restype = c.c_void_p
lib.ccr_sim_destroy.argtypes = [c.c_void_p]
lib.ccr_sim_place_arrow.argtypes = [c.c_void_p, c.c_int32, c.c_int32]
lib.ccr_sim_place_arrow.restype = c.c_bool
lib.ccr_sim_step.argtypes = [c.c_void_p, c.c_uint32]
lib.ccr_sim_step.restype = c.c_bool
lib.ccr_sim_unit_count.argtypes = [c.c_void_p]
lib.ccr_sim_unit_count.restype = c.c_uint32
lib.ccr_sim_unit.argtypes = [c.c_void_p, c.c_uint32, c.POINTER(SimUnit)]
lib.ccr_sim_unit.restype = c.c_bool
lib.ccr_sim_status.argtypes = [c.c_void_p, c.POINTER(SimStatus)]
lib.ccr_sim_status.restype = c.c_bool

# 2. Backward-compatible CCR1 + invalid buffer rejection
tile_out = Tile()
sample = struct.pack("<4sI9f8i", b"CCR1", 1, *([0.0] * 9), -1, -1, 0, 0, 0, -1, 0, 0)
assert lib.ccr_tile(sample, len(sample), 0, c.byref(tile_out))
assert not lib.ccr_tile(sample, len(sample) - 1, 0, c.byref(tile_out))
assert not lib.ccr_tile(sample, len(sample), 1, c.byref(tile_out))
assert not lib.ccr_tile(sample[:44] + struct.pack("<i", 1) + sample[48:], len(sample), 0, c.byref(tile_out))
assert not lib.ccr_tile(sample[:8] + struct.pack("<f", float("nan")) + sample[12:], len(sample), 0, c.byref(tile_out))

# 3. Validate all exported CCR2 boards independently for each edition (Mac alone, iOS alone)
archives = sorted((WORK / "android").glob("*/boards.zip"))
assert archives, "Build Android boards first with tools/build.py android <copy> --boards"

hdr = BoardHeader()
fence_out = Fence()
bridge_out = Bridge()
ent_out = Entity()
spawn_out = SpawnItem()
cond_out = Condition()
i32_out = c.c_int32()

for path in archives:
    platform = path.parent.name
    # Also check ARM64 Android ELF header of libccrboard.so in the same folder
    so = path.parent / "libccrboard.so"
    so_hdr = so.read_bytes()[:20]
    assert so_hdr[:6] == b"\x7fELF\x02\x01" and so_hdr[16:20] == b"\x03\0\xb7\0", f"Bad ARM64 ELF: {so}"

    totals = [0, 0, 0, 0, 0]
    with zipfile.ZipFile(path) as z:
        board_files = [n for n in z.namelist() if n.endswith(".board")]
        for name in board_files:
            data = z.read(name)
            assert lib.ccr_board_info(data, len(data), c.byref(hdr)), name
            assert hdr.magic == b"CCR2"
            # Truncated and corrupted buffers must be rejected
            assert not lib.ccr_board_info(data[:-1], len(data) - 1, c.byref(hdr)), name
            bad_nan = data[:92] + struct.pack("<f", float("nan")) + data[96:]
            assert not lib.ccr_board_info(bad_nan, len(bad_nan), c.byref(hdr)), name
            for i in range(hdr.tile_count):
                assert lib.ccr_tile(data, len(data), i, c.byref(tile_out)), (name, i)
            for i in range(hdr.fence_count):
                assert lib.ccr_fence(data, len(data), i, c.byref(fence_out)), (name, i)
            for i in range(hdr.bridge_count):
                assert lib.ccr_bridge(data, len(data), i, c.byref(bridge_out)), (name, i)
            for i in range(hdr.bridge_node_count):
                assert lib.ccr_bridge_node(data, len(data), i, c.byref(i32_out)), (name, i)
            for i in range(hdr.entity_count):
                assert lib.ccr_entity(data, len(data), i, c.byref(ent_out)), (name, i)
            for i in range(hdr.spawn_count):
                assert lib.ccr_spawn_item(data, len(data), i, c.byref(spawn_out)), (name, i)
            for i in range(hdr.path_node_count):
                assert lib.ccr_path_node(data, len(data), i, c.byref(i32_out)), (name, i)
            for i in range(hdr.condition_count):
                assert lib.ccr_condition(data, len(data), i, c.byref(cond_out)), (name, i)
            totals[0] += hdr.tile_count
            totals[1] += hdr.fence_count
            totals[2] += hdr.bridge_count
            totals[3] += hdr.entity_count
            totals[4] += hdr.condition_count

        # 4. Native one-board 3D render + touch pick verification (strictly single-edition)
        board_name = "lavelle_constellation1_turnup.board"
        board = z.read(board_name)
        assert lib.ccr_board_info(board, len(board), c.byref(hdr))
        W, H = 640, 480
        buf1 = (c.c_uint32 * (W * H))()
        buf2 = (c.c_uint32 * (W * H))()
        assert lib.ccr_render_board(board, len(board), buf1, W, H, 0.0, 0.0, 1.0, -1)
        assert lib.ccr_render_board(board, len(board), buf2, W, H, 0.0, 0.0, 1.0, 17)
        assert bytes(buf1) != bytes(buf2), "Selecting tile 17 must visibly change render"
        img = Image.frombytes("RGBA", (W, H), bytes(buf2))
        img.save(WORK / f"t/android-{platform.lower()}-render.png")
        assert len(img.getcolors(maxcolors=65536) or ()) >= 8, "Rendered board should contain shaded tiles, fences and entities"
        # Touch picking: every walkable tile's projected center must pick that exact tile!
        assert lib.ccr_pick_tile(board, len(board), W, H, 2.0, 2.0, 0.0, 0.0, 1.0) == -1
        picked_ok = 0
        tx, ty = c.c_float(), c.c_float()
        for tid in range(hdr.tile_count):
            assert lib.ccr_tile(board, len(board), tid, c.byref(tile_out))
            if tile_out.type != 0:
                continue
            assert lib.ccr_project_tile(board, len(board), W, H, 0.0, 0.0, 1.0, tid, c.byref(tx), c.byref(ty))
            got = lib.ccr_pick_tile(board, len(board), W, H, tx.value, ty.value, 0.0, 0.0, 1.0)
            assert got == tid, f"{platform} touch pick mismatch: expected {tid} at ({tx.value:.1f},{ty.value:.1f}), got {got}"
            picked_ok += 1
        assert picked_ok == 35, picked_ok
        print(f"{platform}: {len(board_files)} boards, {totals[0]} tiles, {totals[1]} fences, "
              f"{totals[2]} bridges, {totals[3]} entities, {totals[4]} conditions, "
              f"render+touch({picked_ok}/{picked_ok}) passed")

# 5. Deterministic movement parity against local Windows GameAssembly.dll reference
REF_SRC = r"""
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

struct BoardHeader {
  char magic[4]; uint32_t tile_count, fence_count, bridge_count, bridge_node_count;
  uint32_t entity_count, spawn_count, path_node_count, condition_count, mode;
  int32_t arrows[5], level_time_sec, score_2star, score_3star, seed, camera_flags;
  float camera_pos[3];
};
struct Tile { float pos[3], normal[3], dir[3]; int32_t exits[4], height, ramp, type, variant; };
struct Fence { int32_t a, b, type; };
struct Bridge { int32_t start, count, type; };
struct Entity { uint16_t kind, flags; int32_t node_id, direction, target_node, p0, p1, es, ec; float r; };
struct Vec3 { float x, y, z; };
struct Quat { float x, y, z, w; };

// Pure math UnityEngine.Quaternion::LookRotation_Injected for headless GameAssembly.dll host test
static void icall_look_rotation(const Vec3* fwd, const Vec3* up, Quat* out) {
  auto norm = [](Vec3 v) -> Vec3 { float l = sqrtf(v.x*v.x + v.y*v.y + v.z*v.z); return l > 1e-6f ? Vec3{v.x/l, v.y/l, v.z/l} : Vec3{0,0,1}; };
  auto cross = [](Vec3 a, Vec3 b) -> Vec3 { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; };
  Vec3 z = norm(*fwd), x = norm(cross(*up, z)), y = cross(z, x);
  float m00 = x.x, m01 = y.x, m02 = z.x, m10 = x.y, m11 = y.y, m12 = z.y, m20 = x.z, m21 = y.z, m22 = z.z;
  float tr = m00 + m11 + m22;
  if (tr > 0.f) {
    float s = sqrtf(tr + 1.f) * 2.f;
    *out = {(m21 - m12)/s, (m02 - m20)/s, (m10 - m01)/s, 0.25f*s};
  } else if (m00 > m11 && m00 > m22) {
    float s = sqrtf(1.f + m00 - m11 - m22) * 2.f;
    *out = {0.25f*s, (m01 + m10)/s, (m02 + m20)/s, (m21 - m12)/s};
  } else if (m11 > m22) {
    float s = sqrtf(1.f + m11 - m00 - m22) * 2.f;
    *out = {(m01 + m10)/s, 0.25f*s, (m12 + m21)/s, (m02 - m20)/s};
  } else {
    float s = sqrtf(1.f + m22 - m00 - m11) * 2.f;
    *out = {(m02 + m20)/s, (m12 + m21)/s, 0.25f*s, (m10 - m01)/s};
  }
}
static void icall_quat_slerp(const Quat* a, const Quat* b, float t, Quat* out) {
  float d = a->x*b->x + a->y*b->y + a->z*b->z + a->w*b->w;
  float sgn = d < 0 ? -1.f : 1.f;
  Quat r{a->x*(1-t)+b->x*sgn*t, a->y*(1-t)+b->y*sgn*t, a->z*(1-t)+b->z*sgn*t, a->w*(1-t)+b->w*sgn*t};
  float l = sqrtf(r.x*r.x + r.y*r.y + r.z*r.z + r.w*r.w);
  *out = l > 1e-6f ? Quat{r.x/l, r.y/l, r.z/l, r.w/l} : Quat{0,0,0,1};
}
static void icall_quat_inverse(const Quat* q, Quat* out) {
  *out = {-q->x, -q->y, -q->z, q->w};
}
static void icall_quat_euler(const Vec3* e, Quat* out) {
  float cx = cosf(e->x*0.5f), sx = sinf(e->x*0.5f), cy = cosf(e->y*0.5f), sy = sinf(e->y*0.5f), cz = cosf(e->z*0.5f), sz = sinf(e->z*0.5f);
  *out = {cy*sx*cz + sy*cx*sz, sy*cx*cz - cy*sx*sz, cy*cx*sz - sy*sx*cz, cy*cx*cz + sy*sx*sz};
}
static void icall_quat_from_to(const Vec3* a, const Vec3* b, Quat* out) {
  *out = {0, 0, 0, 1};
}
static void* g_empty_obj_arr = 0;
static void* icall_find_objects(void*) { return g_empty_obj_arr; }
static float icall_animcurve_eval(void*, float t) { return t; }

typedef void* P;
static P g_onew_fn = 0;
static P g_noobj_cls = 0;
static P __attribute__((sysv_abi)) stub_spawn_runtime(P, P, P) {
  return ((P(*)(P))g_onew_fn)(g_noobj_cls);
}
static P __attribute__((sysv_abi)) stub_anim_provider(P, P) { return 0; }
static void __attribute__((sysv_abi)) stub_despawn_runtime(P, P, P) {}
static P __attribute__((sysv_abi)) stub_mesh_transform(P, int32_t, P) { return 0; }
static void __attribute__((sysv_abi)) stub_outcome(P, P, P) {}

struct FakeMethodInfo {
  void* methodPointer; void* invoker; const char* name; void* klass;
  const void* ret; const void* params; void* rgctx; void* generic;
  uint32_t token; uint16_t flags; uint16_t iflags; uint16_t slot; uint8_t param_count; uint8_t bits;
};
static FakeMethodInfo g_mi_spawn{ (void*)stub_spawn_runtime, 0, "S", 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 2, 0 };
static FakeMethodInfo g_mi_anim { (void*)stub_anim_provider,  0, "A", 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 1, 0 };
static FakeMethodInfo g_mi_desp { (void*)stub_despawn_runtime,0, "D", 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 2, 0 };
static FakeMethodInfo g_mi_mesh { (void*)stub_mesh_transform, 0, "M", 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 2, 0 };
static FakeMethodInfo g_mi_out  { (void*)stub_outcome,        0, "O", 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 2, 0 };
int main(int argc, char** argv) {
  if (argc < 3) return 2;
  const char* bpath = argv[1];
  int use_sol = atoi(argv[2]);
  int steps = argc > 3 ? atoi(argv[3]) : 16;

  FILE* f = fopen(bpath, "rb");
  if (!f) return 3;
  fseek(f, 0, SEEK_END); size_t sz = ftell(f); fseek(f, 0, SEEK_SET);
  std::vector<unsigned char> buf(sz); fread(buf.data(), 1, sz, f); fclose(f);

  BoardHeader hdr; memcpy(&hdr, buf.data(), sizeof(hdr));
  size_t off = sizeof(hdr);
  auto* tiles = (const Tile*)(buf.data() + off); off += hdr.tile_count * sizeof(Tile);
  auto* fences = (const Fence*)(buf.data() + off); off += hdr.fence_count * sizeof(Fence);
  auto* bridges = (const Bridge*)(buf.data() + off); off += hdr.bridge_count * sizeof(Bridge);
  auto* bnodes = (const int32_t*)(buf.data() + off); off += hdr.bridge_node_count * sizeof(int32_t);
  auto* ents = (const Entity*)(buf.data() + off);

  HMODULE h = LoadLibraryA("GameAssembly.dll");
  if (!h) { fprintf(stderr, "load failed %lu\n", GetLastError()); return 4; }
  auto G = [&](const char* n) { return (void*)GetProcAddress(h, n); };
  auto setd = (void(*)(const char*))G("il2cpp_set_data_dir");
  auto init = (int(*)(const char*))G("il2cpp_init");
  auto dom = (P(*)())G("il2cpp_domain_get");
  auto aopen = (P(*)(P, const char*))G("il2cpp_domain_assembly_open");
  auto aimg = (P(*)(P))G("il2cpp_assembly_get_image");
  auto cfn = (P(*)(P, const char*, const char*))G("il2cpp_class_from_name");
  auto nested = (P(*)(P, void**))G("il2cpp_class_get_nested_types");
  auto cname = (const char*(*)(P))G("il2cpp_class_get_name");
  auto onew = (P(*)(P))G("il2cpp_object_new");
  auto anew = (P(*)(P, uintptr_t))G("il2cpp_array_new");
  auto meth = (P(*)(P, const char*, int))G("il2cpp_class_get_method_from_name");
  auto inv = (P(*)(P, P, P*, P*))G("il2cpp_runtime_invoke");
  auto cor = (P(*)())G("il2cpp_get_corlib");
  auto fmt = (void(*)(P, char*, int))G("il2cpp_format_exception");
  auto add_icall = (void(*)(const char*, void*))G("il2cpp_add_internal_call");

  char d[600]; GetCurrentDirectoryA(500, d); strcat(d, "\\il2cpp_data");
  for (char* p = d; *p; p++) if (*p == '\\') *p = '/';
  setd(d); init("ref");
  add_icall("UnityEngine.Quaternion::LookRotation_Injected", (void*)icall_look_rotation);
  add_icall("UnityEngine.Quaternion::Slerp_Injected", (void*)icall_quat_slerp);
  add_icall("UnityEngine.Quaternion::Inverse_Injected", (void*)icall_quat_inverse);
  add_icall("UnityEngine.Quaternion::Internal_FromEulerRad_Injected", (void*)icall_quat_euler);
  add_icall("UnityEngine.Quaternion::FromToRotation_Injected", (void*)icall_quat_from_to);
  add_icall("UnityEngine.AnimationCurve::Evaluate", (void*)icall_animcurve_eval);
  g_empty_obj_arr = anew(cfn(cor(), "System", "Object"), 0);
  add_icall("UnityEngine.Object::FindObjectsOfType", (void*)icall_find_objects);
  P img = aimg(aopen(dom(), "Assembly-CSharp"));
  P int_k = cfn(cor(), "System", "Int32");

  auto call = [&](P k, const char* m, int n, P self, P* args) -> P {
    P mt = meth(k, m, n);
    if (!mt) { fprintf(stderr, "no method %s/%d\n", m, n); exit(5); }
    P ex = 0; P r = inv(mt, self, args, &ex);
    if (ex) { char b[1024]=""; fmt(ex, b, sizeof(b)); fprintf(stderr, "EXC %s: %s\n", m, b); exit(6); }
    return r;
  };

  P kDef = cfn(img, "GameDefinition", "GameFieldDefinition");
  P kNodeDef = 0, kFenceDef = 0, kBridgeDef = 0;
  void* it = 0;
  while (P nk = nested(kDef, &it)) {
    const char* s = cname(nk);
    if (!strcmp(s, "GameFieldNodeDef")) kNodeDef = nk;
    else if (!strcmp(s, "FenceDef")) kFenceDef = nk;
    else if (!strcmp(s, "BridgeDef")) kBridgeDef = nk;
  }
  P def = onew(kDef);
  P nArr = anew(kNodeDef, hdr.tile_count);
  for (uint32_t i = 0; i < hdr.tile_count; ++i) {
    P nd = onew(kNodeDef);
    *(int32_t*)((char*)nd + 0x10) = (int32_t)i;
    *(int32_t*)((char*)nd + 0x14) = tiles[i].height;
    memcpy((char*)nd + 0x18, tiles[i].pos, 12);
    memcpy((char*)nd + 0x24, tiles[i].normal, 12);
    memcpy((char*)nd + 0x30, tiles[i].dir, 12);
    *(int32_t*)((char*)nd + 0x3c) = tiles[i].ramp;
    *(int32_t*)((char*)nd + 0x40) = tiles[i].type;
    *(int32_t*)((char*)nd + 0x44) = tiles[i].variant;
    P ex = anew(int_k, 4);
    memcpy((char*)ex + 0x20, tiles[i].exits, 16);
    *(P*)((char*)nd + 0x48) = ex;
    ((P*)((char*)nArr + 0x20))[i] = nd;
  }
  *(P*)((char*)def + 0x18) = nArr;

  P fArr = anew(kFenceDef, hdr.fence_count);
  for (uint32_t i = 0; i < hdr.fence_count; ++i) {
    P fd = onew(kFenceDef);
    *(int32_t*)((char*)fd + 0x10) = fences[i].a;
    *(int32_t*)((char*)fd + 0x14) = fences[i].b;
    *(int32_t*)((char*)fd + 0x18) = fences[i].type;
    ((P*)((char*)fArr + 0x20))[i] = fd;
  }
  *(P*)((char*)def + 0x20) = fArr;

  P bArr = anew(kBridgeDef, hdr.bridge_count);
  for (uint32_t i = 0; i < hdr.bridge_count; ++i) {
    P bd = onew(kBridgeDef);
    P ids = anew(int_k, bridges[i].count);
    memcpy((char*)ids + 0x20, bnodes + bridges[i].start, bridges[i].count * 4);
    *(P*)((char*)bd + 0x10) = ids;
    *(int32_t*)((char*)bd + 0x18) = bridges[i].type;
    ((P*)((char*)bArr + 0x20))[i] = bd;
  }
  *(P*)((char*)def + 0x28) = bArr;

  P kField = cfn(img, "GameLogic", "GameField");
  P field = onew(kField);
  call(kField, ".ctor", 0, field, 0);
  P aInit[] = { def };
  call(kField, "InitFromDefinition", 1, field, aInit);
  call(kField, "InitFromDefinitionPostMeshGenerate", 1, field, aInit);

  P kWorld = cfn(img, "GameLogic", "GameWorld");
  P world = onew(kWorld);
  call(kWorld, ".ctor", 0, world, 0);
  g_onew_fn = (P)onew;
  g_noobj_cls = cfn(img, "GameRuntime", "GameEntityRuntimeNoObject");
  P kSpawnDel = 0, kAnimDel = 0, kDespDel = 0, kMeshDel = 0, kOutDel = 0;
  it = 0;
  while (P nk = nested(kWorld, &it)) {
    const char* s = cname(nk);
    if (!strcmp(s, "EntityCallbackSpawnRuntime")) kSpawnDel = nk;
    else if (!strcmp(s, "EntityCallbackAnimationClipDataProvider")) kAnimDel = nk;
    else if (!strcmp(s, "EntityCallbackDespawnRuntime")) kDespDel = nk;
    else if (!strcmp(s, "EntityCallbackFieldMeshTransform")) kMeshDel = nk;
    else if (!strcmp(s, "EntityCallbackOutcome")) kOutDel = nk;
  }
  auto mkdel = [&](P dk, void* fn, FakeMethodInfo* mi) -> P {
    P dl = onew(dk);
    *(void**)((char*)dl + 0x10) = fn;
    *(void**)((char*)dl + 0x18) = 0;
    *(void**)((char*)dl + 0x20) = 0;
    *(void**)((char*)dl + 0x28) = mi;
    *(void**)((char*)dl + 0x68) = 0;
    return dl;
  };
  *(P*)((char*)world + 0x58) = mkdel(kAnimDel, (void*)stub_anim_provider, &g_mi_anim);
  *(P*)((char*)world + 0x60) = mkdel(kSpawnDel, (void*)stub_spawn_runtime, &g_mi_spawn);
  *(P*)((char*)world + 0x68) = mkdel(kDespDel, (void*)stub_despawn_runtime, &g_mi_desp);
  *(P*)((char*)world + 0x70) = mkdel(kMeshDel, (void*)stub_mesh_transform, &g_mi_mesh);
  *(P*)((char*)world + 0x78) = mkdel(kOutDel, (void*)stub_outcome, &g_mi_out);
  P aSetup[] = { field };
  call(kWorld, "Setup", 1, world, aSetup);

  P kUnit = cfn(img, "GameLogic", "GameEntityUnit");
  P kArrow = cfn(img, "GameLogic", "GameEntityArrow");
  call(kUnit, "LoadConfiguration", 0, 0, 0);

  std::vector<P> units;
  for (uint32_t i = 0; i < hdr.entity_count; ++i) {
    const Entity& e = ents[i];
    if (e.node_id < 0) continue;
    if (e.kind == 1 || e.kind == 2 || e.kind == 3 || e.kind == 4) {
      P u = onew(kUnit);
      int32_t nid = e.node_id, dir = e.direction & 3;
      uint8_t spawned = 0;
      int32_t ut = (e.kind == 4) ? 1 : 0;
      int32_t sub = (e.kind == 2) ? 1 : ((e.kind == 3) ? 2 : 0);
      P args[] = { &nid, &dir, &spawned, &ut, &sub };
      call(kUnit, ".ctor", 5, u, args);
      P ae[] = { u };
      call(kWorld, "AddEntity", 1, world, ae);
      *(P*)((char*)u + 0x78) = 0; // headless AI mode: skip runtime audio/VFX in TriggerEvent
      units.push_back(u);
    } else if (e.kind == 6 && ((e.flags & 1u) || (use_sol && (e.flags & 8u)))) {
      P ar = onew(kArrow);
      int32_t col = 0, nid = e.node_id, dir = e.direction & 3, invt = 4;
      P args[] = { &col, &nid, &dir, &invt };
      call(kArrow, ".ctor", 4, ar, args);
      P ae[] = { ar };
      call(kWorld, "AddEntity", 1, world, ae);
    }
  }

  call(kWorld, "OnWorldStart", 0, world, 0);
  // Read TimePerTurn for ChuChu (unit 0) by stepping small dt and recording every node transition!
  std::vector<int> last_to(units.size(), -999);
  for (size_t i = 0; i < units.size(); ++i) {
    int nf = *(int32_t*)((char*)units[i] + 0xb8);
    int nt = *(int32_t*)((char*)units[i] + 0xbc);
    last_to[i] = nt;
    printf("u%zu: %d->%d\n", i, nf, nt);
  }
  int printed = 1;
  float dt = 0.02f;
  for (int fstep = 0; fstep < 1500 && printed < steps; ++fstep) {
    P au[] = { &dt };
    call(kWorld, "Update", 1, world, au);
    bool changed = false;
    for (size_t i = 0; i < units.size(); ++i) {
      int nt = *(int32_t*)((char*)units[i] + 0xbc);
      if (nt != last_to[i]) {
        int nf = *(int32_t*)((char*)units[i] + 0xb8);
        printf("u%zu: %d->%d\n", i, nf, nt);
        last_to[i] = nt;
        changed = true;
      }
    }
    if (changed) ++printed;
  }
  return 0;
}
"""

run_dir = WORK / "t/run"
run_dir.mkdir(parents=True, exist_ok=True)
shutil.copyfile(ROOT / "build/GameAssembly.dll", run_dir / "GameAssembly.dll")
shutil.copyfile(ROOT / "build/CcrRuntime.dll", run_dir / "CcrRuntime.dll")
ref_cpp = run_dir / "ref_trace.cpp"
ref_exe = run_dir / "ref_trace.exe"
ref_cpp.write_text(REF_SRC, encoding="utf-8")
subprocess.run([COMPILER, "-std=c++20", "-O2", "-static", ref_cpp, "-o", ref_exe], check=True)


def run_cpp_sim_trace(board_bytes, use_solution, n_steps):
    sim = lib.ccr_sim_create(board_bytes, len(board_bytes))
    assert sim
    try:
        assert lib.ccr_board_info(board_bytes, len(board_bytes), c.byref(hdr))
        if use_solution:
            for ei in range(hdr.entity_count):
                assert lib.ccr_entity(board_bytes, len(board_bytes), ei, c.byref(ent_out))
                if ent_out.kind == 6 and (ent_out.flags & 8):
                    assert lib.ccr_sim_place_arrow(sim, ent_out.node_id, ent_out.direction & 3)
        uc = lib.ccr_sim_unit_count(sim)
        traces = [[] for _ in range(uc)]
        u = SimUnit()
        for _ in range(n_steps):
            assert lib.ccr_sim_step(sim, 1)
            for idx in range(uc):
                assert lib.ccr_sim_unit(sim, idx, c.byref(u))
                traces[idx].append((u.node_from, u.node_to))
        st = SimStatus()
        assert lib.ccr_sim_status(sim, c.byref(st))
        return traces, st
    finally:
        lib.ccr_sim_destroy(sim)


def run_win_ref_trace(board_bytes, use_solution, n_steps):
    tmp = run_dir / "tmp.board"
    tmp.write_bytes(board_bytes)
    out = subprocess.check_output([str(ref_exe), str(tmp), str(int(use_solution)), str(n_steps)],
                                  cwd=run_dir, text=True)
    traces = {}
    for line in out.splitlines():
        if line.startswith("u"):
            uid, pair = line.split(": ")
            a, b = map(int, pair.split("->"))
            traces.setdefault(int(uid[1:]), []).append((a, b))
    return [traces[i] for i in sorted(traces)]


# Verify deterministic movement parity against Windows GameAssembly.dll across BOTH editions independently!
for path in archives:
    platform = path.parent.name
    with zipfile.ZipFile(path) as z:
        for bname, use_sol, steps, expect_win in [
            ("lavelle_constellation1_turnup.board", False, 14, False),
            ("lavelle_constellation1_turnup.board", True, 10, True),
            ("lavelle_constellation1_ramps.board", False, 14, False),
            ("level59_plane_12x9_kaput.board", False, 12, False),
        ]:
            bdata = z.read(bname)
            win_tr = run_win_ref_trace(bdata, use_sol, steps)
            cpp_tr, st = run_cpp_sim_trace(bdata, use_sol, steps)
            assert len(win_tr) == len(cpp_tr) and len(win_tr) > 0, (platform, bname)
            # Compare every transition up to rocket arrival / win
            for uid, (wt, ct) in enumerate(zip(win_tr, cpp_tr)):
                n_cmp = min(len(wt), len(ct))
                if expect_win:
                    # Stop comparing at the step ChuChu enters the rocket tile
                    rocket_node = next(
                        ent_out.node_id for ei in range(hdr.entity_count)
                        if lib.ccr_entity(bdata, len(bdata), ei, c.byref(ent_out)) and ent_out.kind == 5
                    )
                    cut = next((i + 1 for i, (_, b) in enumerate(ct) if b == rocket_node), n_cmp)
                    n_cmp = min(n_cmp, cut)
                assert ct[:n_cmp] == wt[:n_cmp], (
                    f"{platform} {bname} sol={use_sol} u{uid} MISMATCH:\n"
                    f"  cpp={ct[:n_cmp]}\n  win={wt[:n_cmp]}"
                )
            if expect_win:
                assert st.outcome == 1 and st.rescued_chuchus == 1, (platform, bname, st.outcome, st.rescued_chuchus)
    print(f"{platform}: deterministic movement parity vs Windows GameAssembly.dll PASSED (4 scenarios)")
