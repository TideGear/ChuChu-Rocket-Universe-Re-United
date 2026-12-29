"""Exercise the portable C++ LAN client (src/portable_lan.cpp) against tools/lan_server.py."""
import ctypes as c
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "work"
DLL = WORK / "t/board.dll"
DLL.parent.mkdir(parents=True, exist_ok=True)
COMPILER = next((WORK / "llvm").glob("*/bin/clang++.exe"))

if not DLL.is_file():
    subprocess.run([COMPILER, "-std=c++20", "-shared", "-O2", "-static",
                    ROOT / "src/board.cpp", ROOT / "src/touch.cpp", ROOT / "src/portable_lan.cpp",
                    "-lws2_32", "-o", DLL], check=True)

lib = c.CDLL(str(DLL))


class CcrLanEvent(c.Structure):
    _fields_ = [
        ("kind", c.c_int32), ("player_index", c.c_int32), ("frame", c.c_int32),
        ("node_id", c.c_int32), ("exit_dir", c.c_int32), ("param", c.c_int32),
        ("text", c.c_char * 64),
    ]


assert c.sizeof(CcrLanEvent) == 88

lib.ccr_lan_create.restype = c.c_void_p
lib.ccr_lan_destroy.argtypes = [c.c_void_p]
lib.ccr_lan_create_lobby.argtypes = [c.c_void_p, c.c_char_p, c.c_uint16]
lib.ccr_lan_create_lobby.restype = c.c_bool
lib.ccr_lan_join_lobby.argtypes = [c.c_void_p, c.c_char_p, c.c_uint16, c.c_char_p]
lib.ccr_lan_join_lobby.restype = c.c_bool
lib.ccr_lan_start_game.argtypes = [c.c_void_p]
lib.ccr_lan_start_game.restype = c.c_bool
lib.ccr_lan_send_ready.argtypes = [c.c_void_p]
lib.ccr_lan_send_ready.restype = c.c_bool
lib.ccr_lan_send_arrow.argtypes = [c.c_void_p, c.c_int32, c.c_int32]
lib.ccr_lan_send_arrow.restype = c.c_bool
lib.ccr_lan_send_scores.argtypes = [c.c_void_p, c.POINTER(c.c_int32), c.POINTER(c.c_int32), c.c_uint32]
lib.ccr_lan_send_scores.restype = c.c_bool
lib.ccr_lan_poll.argtypes = [c.c_void_p, c.POINTER(CcrLanEvent)]
lib.ccr_lan_poll.restype = c.c_bool


def wait_for(client, kind, timeout=15.0):
    end = time.time() + timeout
    ev = CcrLanEvent()
    while time.time() < end:
        while lib.ccr_lan_poll(client, c.byref(ev)):
            if ev.kind == kind:
                return ev
            if ev.kind == 7:
                raise AssertionError("LAN error: " + ev.text.decode("utf-8", "replace"))
        time.sleep(0.02)
    raise AssertionError(f"Timed out waiting for event kind {kind}")


def main():
    srv = subprocess.Popen(
        [sys.executable, str(ROOT / "tools/lan_server.py"), "--bind", "127.0.0.1", "--seconds", "2"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )
    host = lib.ccr_lan_create()
    guest = lib.ccr_lan_create()
    try:
        line = srv.stdout.readline()
        assert "27890" in line, line
        assert lib.ccr_lan_create_lobby(host, b"127.0.0.1", 27890)
        h_join = wait_for(host, 1)
        code = h_join.text
        assert len(code) == 4 and h_join.player_index == 0, (code, h_join.player_index)

        assert lib.ccr_lan_join_lobby(guest, b"127.0.0.1", 27890, code)
        g_join = wait_for(guest, 1)
        assert g_join.player_index == 1 and g_join.text == code

        assert lib.ccr_lan_start_game(host)
        h_load = wait_for(host, 2)
        g_load = wait_for(guest, 2)
        assert h_load.text == g_load.text and len(h_load.text) > 0

        assert lib.ccr_lan_send_ready(host)
        assert lib.ccr_lan_send_ready(guest)
        wait_for(host, 3)
        wait_for(guest, 3)

        assert lib.ccr_lan_send_arrow(host, 40, 1)
        assert lib.ccr_lan_send_arrow(guest, 41, 2)

        h_arrows, g_arrows = [], []
        h_done = g_done = False
        ev = CcrLanEvent()
        end = time.time() + 15.0
        while time.time() < end and not (h_done and g_done):
            while lib.ccr_lan_poll(host, c.byref(ev)):
                if ev.kind == 4:
                    h_arrows.append((ev.player_index, ev.node_id, ev.exit_dir))
                elif ev.kind == 5:
                    h_done = True
            while lib.ccr_lan_poll(guest, c.byref(ev)):
                if ev.kind == 4:
                    g_arrows.append((ev.player_index, ev.node_id, ev.exit_dir))
                elif ev.kind == 5:
                    g_done = True
            time.sleep(0.02)

        assert h_done and g_done, (h_done, g_done)
        assert sorted(h_arrows) == [(0, 40, 1), (1, 41, 2)], h_arrows
        assert sorted(g_arrows) == [(0, 40, 1), (1, 41, 2)], g_arrows

        teams = (c.c_int32 * 2)(0, 1)
        scores = (c.c_int32 * 2)(12, 24)
        assert lib.ccr_lan_send_scores(host, teams, scores, 2)
        assert lib.ccr_lan_send_scores(guest, teams, scores, 2)
        h_res = wait_for(host, 6)
        g_res = wait_for(guest, 6)
        assert h_res.param == 1 and g_res.param == 1
        print(f"portable lan ok: code={code.decode()} map={h_load.text.decode()} arrows={sorted(h_arrows)}")
    finally:
        lib.ccr_lan_destroy(host)
        lib.ccr_lan_destroy(guest)
        srv.terminate()
        try:
            srv.wait(5)
        except Exception:
            srv.kill()


if __name__ == "__main__":
    main()
