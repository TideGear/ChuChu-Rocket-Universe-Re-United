"""Replay tests for the portable iOS-style touch & desktop camera controller (src/touch.cpp + src/board.cpp)."""
import ctypes as c
import math
from pathlib import Path
import subprocess
import zipfile

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "work"
DLL = WORK / "t/board.dll"
DLL.parent.mkdir(parents=True, exist_ok=True)
COMPILER = next((WORK / "llvm").glob("*/bin/clang++.exe"))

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


class Entity(c.Structure):
    _fields_ = [
        ("kind", c.c_uint16), ("flags", c.c_uint16),
        ("node_id", c.c_int32), ("direction", c.c_int32), ("target_node", c.c_int32),
        ("param0", c.c_int32), ("param1", c.c_int32),
        ("extra_start", c.c_int32), ("extra_count", c.c_int32),
        ("radius", c.c_float),
    ]


class SimStatus(c.Structure):
    _fields_ = [
        ("tick", c.c_uint32), ("active_units", c.c_uint32), ("rescued_chuchus", c.c_uint32),
        ("dead_chuchus", c.c_uint32), ("arrows_placed", c.c_uint32), ("outcome", c.c_int32),
    ]


class SimExtraStatus(c.Structure):
    _fields_ = [
        ("mode", c.c_uint32), ("stars", c.c_int32), ("bonuses_collected", c.c_uint32),
        ("bonuses_total", c.c_uint32), ("keys_collected", c.c_uint32),
        ("arrow_budget", c.c_int32), ("battle_score", c.c_int32),
    ]


class CcrTouchPoint(c.Structure):
    _fields_ = [
        ("id", c.c_int32), ("x", c.c_float), ("y", c.c_float),
        ("phase", c.c_int32), ("pressure", c.c_float),
    ]


class CcrInputAction(c.Structure):
    _fields_ = [
        ("kind", c.c_int32), ("node_id", c.c_int32), ("exit_dir", c.c_int32),
        ("dx", c.c_float), ("dy", c.c_float),
    ]


class CcrInputState(c.Structure):
    _fields_ = [
        ("yaw", c.c_float), ("pitch", c.c_float), ("zoom", c.c_float),
        ("selected_tile", c.c_int32), ("preview_dir", c.c_int32),
        ("dragging_camera", c.c_uint8), ("swiping_tile", c.c_uint8),
        ("reserved", c.c_uint8 * 2),
    ]


lib.ccr_board_info.argtypes = [c.c_void_p, c.c_size_t, c.POINTER(BoardHeader)]
lib.ccr_board_info.restype = c.c_bool
lib.ccr_entity.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.POINTER(Entity)]
lib.ccr_entity.restype = c.c_bool
lib.ccr_project_tile.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.c_uint32,
                                 c.c_float, c.c_float, c.c_float, c.c_uint32,
                                 c.POINTER(c.c_float), c.POINTER(c.c_float)]
lib.ccr_project_tile.restype = c.c_bool
lib.ccr_dir_for_screen_vector.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.c_uint32,
                                          c.c_float, c.c_float, c.c_float, c.c_int32,
                                          c.c_float, c.c_float]
lib.ccr_dir_for_screen_vector.restype = c.c_int32
lib.ccr_sim_create.argtypes = [c.c_void_p, c.c_size_t]
lib.ccr_sim_create.restype = c.c_void_p
lib.ccr_sim_destroy.argtypes = [c.c_void_p]
lib.ccr_sim_reset.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t, c.c_bool]
lib.ccr_sim_reset.restype = c.c_bool
lib.ccr_sim_place_arrow.argtypes = [c.c_void_p, c.c_int32, c.c_int32]
lib.ccr_sim_place_arrow.restype = c.c_bool
lib.ccr_sim_remove_arrow.argtypes = [c.c_void_p, c.c_int32]
lib.ccr_sim_remove_arrow.restype = c.c_bool
lib.ccr_sim_has_arrow.argtypes = [c.c_void_p, c.c_int32]
lib.ccr_sim_has_arrow.restype = c.c_int32
lib.ccr_sim_step.argtypes = [c.c_void_p, c.c_uint32]
lib.ccr_sim_step.restype = c.c_bool
lib.ccr_sim_status.argtypes = [c.c_void_p, c.POINTER(SimStatus)]
lib.ccr_sim_status.restype = c.c_bool
lib.ccr_sim_extra_status.argtypes = [c.c_void_p, c.POINTER(SimExtraStatus)]
lib.ccr_sim_extra_status.restype = c.c_bool
lib.ccr_sim_consume_events.argtypes = [c.c_void_p]
lib.ccr_sim_consume_events.restype = c.c_uint32
lib.ccr_audio_synth.argtypes = [c.c_uint32, c.c_void_p, c.c_uint32, c.c_uint32]
lib.ccr_audio_synth.restype = c.c_uint32
lib.ccr_sim_render.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p,
                               c.c_uint32, c.c_uint32, c.c_float, c.c_float, c.c_float,
                               c.c_int32, c.c_int32]
lib.ccr_sim_render.restype = c.c_bool
lib.ccr_sim_render_ex.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p,
                                  c.c_uint32, c.c_uint32, c.c_float, c.c_float, c.c_float,
                                  c.c_int32, c.c_int32, c.c_float]
lib.ccr_sim_render_ex.restype = c.c_bool
lib.ccr_input_create.argtypes = [c.c_float, c.c_float, c.c_float]
lib.ccr_input_create.restype = c.c_void_p
lib.ccr_input_destroy.argtypes = [c.c_void_p]
lib.ccr_input_resize.argtypes = [c.c_void_p, c.c_float, c.c_float, c.c_float]
lib.ccr_input_reset.argtypes = [c.c_void_p]
lib.ccr_input_touch.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t,
                                c.POINTER(CcrTouchPoint), c.c_uint32, c.c_float,
                                c.POINTER(CcrInputAction)]
lib.ccr_input_touch.restype = c.c_bool
lib.ccr_input_desktop.argtypes = [c.c_void_p, c.c_float, c.c_float, c.c_float, c.c_float]
lib.ccr_input_desktop.restype = c.c_bool
lib.ccr_input_back.argtypes = [c.c_void_p, c.POINTER(CcrInputAction)]
lib.ccr_input_back.restype = c.c_bool
lib.ccr_input_state.argtypes = [c.c_void_p, c.POINTER(CcrInputState)]
lib.ccr_input_state.restype = c.c_bool

W, H = 640, 480


def send(inp, board, pts, dt=0.016):
    arr = (CcrTouchPoint * len(pts))(*pts) if pts else None
    act = CcrInputAction()
    assert lib.ccr_input_touch(inp, board, len(board), arr, len(pts), dt, c.byref(act))
    st = CcrInputState()
    assert lib.ccr_input_state(inp, c.byref(st))
    return act, st


def proj(board, node_id, yaw=0.0, pitch=0.0, zoom=1.0):
    x, y = c.c_float(), c.c_float()
    assert lib.ccr_project_tile(board, len(board), W, H, yaw, pitch, zoom, node_id, c.byref(x), c.byref(y))
    return x.value, y.value


def test_edition(archive_path):
    platform = archive_path.parent.name
    with zipfile.ZipFile(archive_path) as z:
        board = z.read("lavelle_constellation1_turnup.board")
    hdr = BoardHeader()
    assert lib.ccr_board_info(board, len(board), c.byref(hdr))

    # Find hint arrow(s) from the board itself (so the test stays 100% single-edition)
    hints = []
    ent = Entity()
    for i in range(hdr.entity_count):
        assert lib.ccr_entity(board, len(board), i, c.byref(ent))
        if ent.kind == 6:
            hints.append((ent.node_id, ent.direction))
    assert hints, f"No hint arrows found in {platform}"
    node_id, want_dir = hints[0]
    tx, ty = proj(board, node_id)

    # 1. One-finger swipe on tile -> preview arrow during move, PlaceArrow on release
    inp = lib.ccr_input_create(float(W), float(H), 160.0)
    try:
        # Swipe up-screen (0, -60) first, verify preview dir matches ccr_dir_for_screen_vector
        act, st = send(inp, board, [CcrTouchPoint(1, tx, ty, 0, 1.0)])
        assert st.swiping_tile == 1 and st.selected_tile == node_id and st.preview_dir == -1 and act.kind == 0
        # Find screen direction that maps to want_dir by sampling 16 angles
        best_vec = None
        for k in range(16):
            ang = k * (2.0 * math.pi / 16.0)
            vx, vy = math.cos(ang) * 60.0, math.sin(ang) * 60.0
            if lib.ccr_dir_for_screen_vector(board, len(board), W, H, 0.0, 0.0, 1.0, node_id, vx, vy) == want_dir:
                best_vec = (vx, vy)
                break
        assert best_vec is not None
        act, st = send(inp, board, [CcrTouchPoint(1, tx + best_vec[0], ty + best_vec[1], 1, 1.0)])
        assert st.preview_dir == want_dir and act.kind == 0
        act, st = send(inp, board, [CcrTouchPoint(1, tx + best_vec[0], ty + best_vec[1], 3, 1.0)])
        assert act.kind == 1 and act.node_id == node_id and act.exit_dir == want_dir
        assert st.swiping_tile == 0 and st.preview_dir == -1

        # 2. Tap on tile (within slop) -> RemoveArrow
        send(inp, board, [CcrTouchPoint(2, tx, ty, 0, 1.0)])
        act, st = send(inp, board, [CcrTouchPoint(2, tx + 3.0, ty - 2.0, 3, 1.0)])
        assert act.kind == 2 and act.node_id == node_id

        # 3. Off-tile 1-finger drag rotates camera & damps momentum over falloffTime
        send(inp, board, [CcrTouchPoint(3, 10.0, 10.0, 0, 1.0)])
        _, st1 = send(inp, board, [CcrTouchPoint(3, 90.0, 50.0, 1, 1.0)])
        assert abs(st1.yaw) > 0.05 and abs(st1.pitch) > 0.02 and st1.dragging_camera == 1
        send(inp, board, [CcrTouchPoint(3, 90.0, 50.0, 3, 1.0)])
        y_rel = st1.yaw
        _, st_early = send(inp, board, [], dt=0.02)
        early_delta = abs(st_early.yaw - y_rel)
        assert early_delta > 1e-3  # coasted after release
        for _ in range(150):
            _, st_mid_coast = send(inp, board, [], dt=0.02)
        _, st_late = send(inp, board, [], dt=0.02)
        assert abs(st_late.yaw - st_mid_coast.yaw) < early_delta * 0.1  # decayed smoothly
        for _ in range(500):
            _, st_end = send(inp, board, [], dt=0.02)
        y_after = st_end.yaw
        _, st_stop = send(inp, board, [], dt=0.02)
        assert abs(st_stop.yaw - y_after) < 1e-5  # fully stopped

        # 4. Rotated camera swipe still matches screen direction (use clean ~48 deg yaw)
        lib.ccr_input_reset(inp)
        assert lib.ccr_input_desktop(inp, 1.0, 0.0, 0.0, 0.6)
        st_rot_cam = CcrInputState()
        assert lib.ccr_input_state(inp, c.byref(st_rot_cam))
        rx, ry = proj(board, node_id, st_rot_cam.yaw, st_rot_cam.pitch, st_rot_cam.zoom)
        send(inp, board, [CcrTouchPoint(4, rx, ry, 0, 1.0)])
        _, st_rot = send(inp, board, [CcrTouchPoint(4, rx + 60.0, ry, 1, 1.0)])
        want_rot = lib.ccr_dir_for_screen_vector(board, len(board), W, H, st_rot_cam.yaw, st_rot_cam.pitch, st_rot_cam.zoom, node_id, 60.0, 0.0)
        assert st_rot.preview_dir == want_rot, (st_rot_cam.yaw, st_rot_cam.pitch, st_rot.swiping_tile, st_rot.selected_tile, node_id, st_rot.preview_dir, want_rot)
        act_rot, _ = send(inp, board, [CcrTouchPoint(4, rx + 60.0, ry, 3, 1.0)])
        assert act_rot.kind == 1 and act_rot.exit_dir == want_rot

        # 5. Two-finger pinch/drag interrupts an active 1-finger tile swipe (no stray arrow!)
        lib.ccr_input_reset(inp)
        send(inp, board, [CcrTouchPoint(5, tx, ty, 0, 1.0)])
        _, st_mid = send(inp, board, [CcrTouchPoint(5, tx + 40.0, ty, 1, 1.0)])
        assert st_mid.swiping_tile == 1
        # Second finger lands -> cancels swipe
        act2, st2 = send(inp, board, [CcrTouchPoint(5, tx + 40.0, ty, 2, 1.0), CcrTouchPoint(6, tx + 140.0, ty, 0, 1.0)])
        assert st2.swiping_tile == 0 and act2.kind == 0
        # Spread fingers apart & shift right -> zoom increases, yaw changes
        act2, st3 = send(inp, board, [CcrTouchPoint(5, tx + 20.0, ty, 1, 1.0), CcrTouchPoint(6, tx + 220.0, ty, 1, 1.0)])
        assert st3.zoom > 1.2 and act2.kind == 0
        act2, st4 = send(inp, board, [CcrTouchPoint(5, tx + 20.0, ty, 3, 1.0), CcrTouchPoint(6, tx + 220.0, ty, 3, 1.0)])
        assert act2.kind == 0

        # 6. Three-finger touch & Cancelled phase abort gestures cleanly
        lib.ccr_input_reset(inp)
        send(inp, board, [CcrTouchPoint(7, tx, ty, 0, 1.0)])
        act3, st3f = send(inp, board, [CcrTouchPoint(7, tx, ty, 2, 1.0), CcrTouchPoint(8, 20.0, 20.0, 0, 1.0), CcrTouchPoint(9, 40.0, 40.0, 0, 1.0)])
        assert act3.kind == 0 and st3f.swiping_tile == 0 and st3f.dragging_camera == 0
        send(inp, board, [CcrTouchPoint(10, tx, ty, 0, 1.0)])
        actc, stc = send(inp, board, [CcrTouchPoint(10, tx + 50.0, ty, 4, 1.0)])
        assert actc.kind == 0 and stc.swiping_tile == 0 and stc.dragging_camera == 0

        # 7. DPI scaling: 35px drag triggers swipe at 160 DPI (~25px threshold) but NOT at 480 DPI (~76px threshold)
        lib.ccr_input_reset(inp)
        lib.ccr_input_resize(inp, float(W), float(H), 160.0)
        send(inp, board, [CcrTouchPoint(11, tx, ty, 0, 1.0)])
        _, st_160 = send(inp, board, [CcrTouchPoint(11, tx + 35.0, ty, 1, 1.0)])
        assert st_160.preview_dir >= 0
        send(inp, board, [CcrTouchPoint(11, tx + 35.0, ty, 4, 1.0)])

        lib.ccr_input_resize(inp, float(W), float(H), 480.0)
        send(inp, board, [CcrTouchPoint(12, tx, ty, 0, 1.0)])
        _, st_480 = send(inp, board, [CcrTouchPoint(12, tx + 35.0, ty, 1, 1.0)])
        assert st_480.preview_dir == -1
        send(inp, board, [CcrTouchPoint(12, tx + 35.0, ty, 4, 1.0)])

        # 8. Back gesture cancels active swipe first, then emits Back when idle
        lib.ccr_input_resize(inp, float(W), float(H), 160.0)
        send(inp, board, [CcrTouchPoint(13, tx, ty, 0, 1.0)])
        back_act = CcrInputAction()
        assert lib.ccr_input_back(inp, c.byref(back_act)) and back_act.kind == 0
        assert lib.ccr_input_back(inp, c.byref(back_act)) and back_act.kind == 3

        # 9. Desktop camera orbit, clean stop, and zoom clamping
        lib.ccr_input_reset(inp)
        assert lib.ccr_input_desktop(inp, 1.0, 0.5, 0.0, 0.25)
        st_d1 = CcrInputState()
        assert lib.ccr_input_state(inp, c.byref(st_d1))
        assert st_d1.yaw > 0.2 and st_d1.pitch > 0.1
        assert lib.ccr_input_desktop(inp, 0.0, 0.0, 0.0, 0.25)
        st_d2 = CcrInputState()
        assert lib.ccr_input_state(inp, c.byref(st_d2))
        assert abs(st_d2.yaw - st_d1.yaw) < 1e-6 and abs(st_d2.pitch - st_d1.pitch) < 1e-6
        for _ in range(50):
            lib.ccr_input_desktop(inp, 0.0, 0.0, 5.0, 0.016)
        assert lib.ccr_input_state(inp, c.byref(st_d2)) and abs(st_d2.zoom - 4.0) < 1e-5
        for _ in range(50):
            lib.ccr_input_desktop(inp, 0.0, 0.0, -5.0, 0.016)
        assert lib.ccr_input_state(inp, c.byref(st_d2)) and abs(st_d2.zoom - 0.25) < 1e-5

        # 10. End-to-end swipe -> live sim render -> win -> reset -> remove arrow
        lib.ccr_input_reset(inp)
        sim = lib.ccr_sim_create(board, len(board))
        assert sim
        try:
            for hn, hd in hints:
                hx, hy = proj(board, hn)
                sv = None
                for k in range(16):
                    ang = k * (2.0 * math.pi / 16.0)
                    vx, vy = math.cos(ang) * 60.0, math.sin(ang) * 60.0
                    if lib.ccr_dir_for_screen_vector(board, len(board), W, H, 0.0, 0.0, 1.0, hn, vx, vy) == hd:
                        sv = (vx, vy)
                        break
                assert sv is not None
                send(inp, board, [CcrTouchPoint(20, hx, hy, 0, 1.0)])
                act_w, _ = send(inp, board, [CcrTouchPoint(20, hx + sv[0], hy + sv[1], 3, 1.0)])
                assert act_w.kind == 1 and lib.ccr_sim_place_arrow(sim, act_w.node_id, act_w.exit_dir)
                assert lib.ccr_sim_has_arrow(sim, act_w.node_id) == act_w.exit_dir

            # Render live sim frame with preview arrow + smooth interpolation
            buf = (c.c_uint32 * (W * H))()
            assert lib.ccr_sim_render_ex(sim, board, len(board), buf, W, H, 0.0, 0.0, 1.0, node_id, want_dir, 0.5)
            out_png = WORK / "t" / f"portable-{platform}-sim.png"
            img = Image.frombuffer("RGBA", (W, H), bytes(buf), "raw", "RGBA", 0, 1)
            img.save(out_png)
            assert len(img.getcolors(maxcolors=2048) or []) > 8

            # Step simulation to win!
            ss = SimStatus()
            for _ in range(40):
                assert lib.ccr_sim_step(sim, 1)
                assert lib.ccr_sim_status(sim, c.byref(ss))
                if ss.outcome != 0:
                    break
            assert ss.outcome == 1 and ss.rescued_chuchus > 0, (platform, ss.outcome, ss.rescued_chuchus, ss.dead_chuchus)
            ex = SimExtraStatus()
            assert lib.ccr_sim_extra_status(sim, c.byref(ex))
            assert ex.stars == 3, (platform, ex.stars, ex.arrow_budget, ss.arrows_placed)

            # Event mask + PCM audio synthesis checks
            ev = lib.ccr_sim_consume_events(sim)
            assert (ev & 1) and (ev & 4) and (ev & 32), f"Missing event bits: {ev}"
            assert lib.ccr_sim_consume_events(sim) == 0
            pcm = (c.c_int16 * 8192)()
            for bit in (1, 2, 4, 8, 16, 32, 64):
                n_frames = lib.ccr_audio_synth(bit, pcm, 8192, 22050)
                assert n_frames > 500 and any(pcm[k] != 0 for k in range(n_frames)), (bit, n_frames)

            # Reset keeping arrows, then remove arrow, then reset clearing arrows
            assert lib.ccr_sim_reset(sim, board, len(board), False)
            assert lib.ccr_sim_has_arrow(sim, node_id) == want_dir
            assert lib.ccr_sim_remove_arrow(sim, node_id)
            assert (lib.ccr_sim_consume_events(sim) & 2) != 0
            assert lib.ccr_sim_has_arrow(sim, node_id) == -1
            assert lib.ccr_sim_reset(sim, board, len(board), True)
            assert lib.ccr_sim_status(sim, c.byref(ss)) and ss.arrows_placed == 0
        finally:
            lib.ccr_sim_destroy(sim)

        # 11. Verify manifest.json, extended entities (teleport/mousehole/springboard/spawner), and signed APK structure
        with zipfile.ZipFile(archive_path) as z:
            import json
            assert "manifest.json" in z.namelist()
            mf = json.loads(z.read("manifest.json").decode("utf-8"))
            assert len(mf["boards"]) >= 200 and mf["boards"][0]["title"]
            found_kinds = set()
            for name in z.namelist():
                if not name.endswith(".board"):
                    continue
                b = z.read(name)
                bh = BoardHeader()
                assert lib.ccr_board_info(b, len(b), c.byref(bh))
                e = Entity()
                kinds = set()
                for i in range(bh.entity_count):
                    lib.ccr_entity(b, len(b), i, c.byref(e))
                    if e.kind in (7, 8, 9, 10, 11, 12, 16, 18, 24, 25):
                        kinds.add(e.kind)
                if kinds - found_kinds:
                    s2 = lib.ccr_sim_create(b, len(b))
                    assert s2 and lib.ccr_sim_step(s2, 10)
                    lib.ccr_sim_destroy(s2)
                    found_kinds |= kinds
                if found_kinds == {7, 8, 9, 10, 11, 12, 16, 18, 24, 25}:
                    break
            assert found_kinds == {7, 8, 9, 10, 11, 12, 16, 18, 24, 25}, (platform, found_kinds)

        apk_path = archive_path.parent / f"ReUnited-{platform}.apk"
        if apk_path.is_file():
            with zipfile.ZipFile(apk_path) as apk:
                names = set(apk.namelist())
                assert {"AndroidManifest.xml", "classes.dex", "lib/arm64-v8a/libccrboard.so", "assets/boards.zip"} <= names
                so_info = apk.getinfo("lib/arm64-v8a/libccrboard.so")
                assert so_info.compress_type == zipfile.ZIP_STORED, "libccrboard.so must be uncompressed for 16KB mmap"
    finally:
        lib.ccr_input_destroy(inp)
    print(f"touch+sim+audio+apk ok ({platform}): swipe, tap-remove, drag+falloff, rotated, 2-finger pinch/interrupt, 3-finger/cancel, DPI, back, desktop, win, reset, kinds={sorted(found_kinds)}")


def main():
    archives = sorted((WORK / "android").glob("*/boards.zip"))
    assert archives, "No work/android/*/boards.zip found"
    for path in archives:
        test_edition(path)
    print("touch ok")


if __name__ == "__main__":
    main()
