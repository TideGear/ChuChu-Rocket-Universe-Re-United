"""Cross-platform interactive portable player backed by src/board.cpp + src/touch.cpp.

Runs identically from either a Mac 1.2.1 or iOS 1.3.0 CCR2 boards.zip archive
without Unity or game code binaries.
"""
import argparse
import ctypes as c
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tkinter as tk
from tkinter import ttk
import wave
import zipfile

try:
    import winsound
except ImportError:
    winsound = None

from PIL import Image, ImageTk

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "work"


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


def build_library():
    ext = {"win32": ".dll", "darwin": ".dylib"}.get(sys.platform, ".so")
    out = WORK / "t" / ("board" + ext)
    out.parent.mkdir(parents=True, exist_ok=True)
    srcs = [ROOT / "src/board.cpp", ROOT / "src/touch.cpp", ROOT / "src/portable_lan.cpp",
            ROOT / "src/board.h", ROOT / "src/portable_lan.h"]
    if out.is_file() and all(out.stat().st_mtime >= s.stat().st_mtime for s in srcs):
        return out
    compiler = next((WORK / "llvm").glob("*/bin/clang++.exe"), None) if sys.platform == "win32" else None
    if compiler is None:
        compiler = shutil.which("clang++") or shutil.which("g++")
    if not compiler:
        raise RuntimeError("No C++20 compiler found (install clang++ or run setup first).")
    flags = [str(compiler), "-std=c++20", "-shared", "-O2"]
    if sys.platform == "win32":
        flags.append("-static")
    else:
        flags.append("-fPIC")
    flags += [str(ROOT / "src/board.cpp"), str(ROOT / "src/touch.cpp"), str(ROOT / "src/portable_lan.cpp"), "-o", str(out)]
    if sys.platform == "win32":
        flags.append("-lws2_32")
    subprocess.run(flags, check=True)
    return out


def load_lib(path):
    lib = c.CDLL(str(path))
    lib.ccr_board_info.argtypes = [c.c_void_p, c.c_size_t, c.POINTER(BoardHeader)]
    lib.ccr_board_info.restype = c.c_bool
    lib.ccr_sim_create.argtypes = [c.c_void_p, c.c_size_t]
    lib.ccr_sim_create.restype = c.c_void_p
    lib.ccr_sim_destroy.argtypes = [c.c_void_p]
    lib.ccr_sim_reset.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t, c.c_bool]
    lib.ccr_sim_reset.restype = c.c_bool
    lib.ccr_sim_place_arrow.argtypes = [c.c_void_p, c.c_int32, c.c_int32]
    lib.ccr_sim_place_arrow.restype = c.c_bool
    lib.ccr_sim_remove_arrow.argtypes = [c.c_void_p, c.c_int32]
    lib.ccr_sim_remove_arrow.restype = c.c_bool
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
    lib.ccr_input_reset.argtypes = [c.c_void_p]
    lib.ccr_input_touch.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t,
                                    c.POINTER(CcrTouchPoint), c.c_uint32, c.c_float,
                                    c.POINTER(CcrInputAction)]
    lib.ccr_input_touch.restype = c.c_bool
    lib.ccr_input_desktop.argtypes = [c.c_void_p, c.c_float, c.c_float, c.c_float, c.c_float]
    lib.ccr_input_desktop.restype = c.c_bool
    lib.ccr_input_state.argtypes = [c.c_void_p, c.POINTER(CcrInputState)]
    lib.ccr_input_state.restype = c.c_bool
    return lib


class PortablePlayer:
    W, H = 800, 560
    MODE_NAMES = ("Puzzle", "Challenge", "Battle", "Boss")
    SAMPLE_RATE = 22050

    def __init__(self, edition, board_filter=None):
        self.lib = load_lib(build_library())
        self.edition = edition
        self.archive_path = WORK / "android" / edition / "boards.zip"
        if not self.archive_path.is_file():
            raise FileNotFoundError(f"Missing {self.archive_path}; run tools/build.py android <copy> --boards first.")
        self.zip = zipfile.ZipFile(self.archive_path)
        self.progress_path = self.archive_path.parent / "progress.json"
        self.solved = {}
        if self.progress_path.is_file():
            try:
                raw = json.loads(self.progress_path.read_text(encoding="utf-8"))
                self.solved = {k: (int(v) if isinstance(v, int) and not isinstance(v, bool) else (1 if v else 0))
                               for k, v in raw.items() if v}
            except Exception:
                self.solved = {}

        self.entries = []
        if "manifest.json" in self.zip.namelist():
            mf = json.loads(self.zip.read("manifest.json").decode("utf-8"))
            self.entries = mf.get("boards", [])
        if not self.entries:
            self.entries = [{"file": n, "title": n, "mode": 255} for n in sorted(self.zip.namelist()) if n.endswith(".board")]
        self.names = [e["file"] for e in self.entries]
        self.label_to_file = {}
        labels = [self._label_for(e) for e in self.entries]
        self.pcm_buf = (c.c_int16 * (self.SAMPLE_RATE // 4 + 64))()

        self.sim = None
        self.board = b""
        self.board_name = ""
        self.board_title = ""
        self.playing = False
        self.tick_acc = 0.0
        self.keys = set()
        self.right_drag = None
        self.left_down = False
        self.buf = (c.c_uint32 * (self.W * self.H))()
        self.inp = self.lib.ccr_input_create(float(self.W), float(self.H), 96.0)

        self.root = tk.Tk()
        self.root.title(f"ChuChu Rocket! Universe Portable ({edition})")
        self.root.protocol("WM_DELETE_WINDOW", self.close)

        top = ttk.Frame(self.root, padding=6)
        top.pack(fill="x")
        ttk.Label(top, text="Board:").pack(side="left")
        self.var_board = tk.StringVar()
        self.combo = ttk.Combobox(top, textvariable=self.var_board, values=labels, width=48, state="readonly")
        self.combo.pack(side="left", padx=6)
        self.combo.bind("<<ComboboxSelected>>", lambda _e: self.load_board(self.label_to_file[self.var_board.get()]))
        self.btn_play = ttk.Button(top, text="Play (Space)", command=self.toggle_play)
        self.btn_play.pack(side="left", padx=3)
        ttk.Button(top, text="Reset (R)", command=lambda: self.reset(False)).pack(side="left", padx=3)
        ttk.Button(top, text="Clear (C)", command=lambda: self.reset(True)).pack(side="left", padx=3)

        self.canvas = tk.Canvas(self.root, width=self.W, height=self.H, bg="#121834", highlightthickness=0)
        self.canvas.pack()
        self.img_item = None
        self.photo = None

        self.hud = ttk.Label(self.root, padding=6, anchor="w",
                             text="Drag on a tile to place an arrow; click arrow to remove; WASD/Arrows or right-drag to rotate; wheel/-/+ to zoom.")
        self.hud.pack(fill="x")

        self.canvas.bind("<ButtonPress-1>", self.on_l_down)
        self.canvas.bind("<B1-Motion>", self.on_l_move)
        self.canvas.bind("<ButtonRelease-1>", self.on_l_up)
        self.canvas.bind("<ButtonPress-3>", lambda e: setattr(self, "right_drag", (e.x, e.y)))
        self.canvas.bind("<B3-Motion>", self.on_r_move)
        self.canvas.bind("<ButtonRelease-3>", lambda _e: setattr(self, "right_drag", None))
        self.canvas.bind("<MouseWheel>", self.on_wheel)
        self.canvas.bind("<Button-4>", lambda _e: self.lib.ccr_input_desktop(self.inp, 0.0, 0.0, 1.0, 0.016))
        self.canvas.bind("<Button-5>", lambda _e: self.lib.ccr_input_desktop(self.inp, 0.0, 0.0, -1.0, 0.016))
        self.root.bind("<KeyPress>", self.on_key_down)
        self.root.bind("<KeyRelease>", self.on_key_up)

        initial = next((n for n in self.names if board_filter and board_filter.lower() in n.lower()),
                       "lavelle_constellation1_turnup.board" if "lavelle_constellation1_turnup.board" in self.names else self.names[0])
        self.load_board(initial)
        self.root.after(16, self.frame)

    def _label_for(self, entry):
        n = self.solved.get(entry["file"], 0)
        star = ("\u2605" * n + " ") if n > 0 else ""
        mode = self.MODE_NAMES[entry["mode"]] if 0 <= entry["mode"] < 4 else "Level"
        lbl = f"{star}{entry['title']} [{mode}] ({entry['file']})"
        self.label_to_file[lbl] = entry["file"]
        return lbl

    def _mark_solved(self, fname, stars=1):
        stars = max(1, min(3, int(stars)))
        if stars <= self.solved.get(fname, 0):
            return
        self.solved[fname] = stars
        try:
            self.progress_path.write_text(json.dumps(dict(sorted(self.solved.items())), indent=2), encoding="utf-8")
        except Exception:
            pass
        self.label_to_file.clear()
        labels = [self._label_for(e) for e in self.entries]
        self.combo.configure(values=labels)
        cur_entry = next((e for e in self.entries if e["file"] == self.board_name), None)
        if cur_entry:
            self.var_board.set(self._label_for(cur_entry))

    def _play_events(self):
        if not self.sim:
            return
        mask = self.lib.ccr_sim_consume_events(self.sim)
        if not mask or not winsound:
            return
        n = self.lib.ccr_audio_synth(mask, self.pcm_buf, len(self.pcm_buf), self.SAMPLE_RATE)
        if n > 0:
            buf = io.BytesIO()
            with wave.open(buf, "wb") as wf:
                wf.setnchannels(1)
                wf.setsampwidth(2)
                wf.setframerate(self.SAMPLE_RATE)
                wf.writeframes(c.string_at(self.pcm_buf, n * 2))
            winsound.PlaySound(buf.getvalue(), winsound.SND_MEMORY | winsound.SND_ASYNC)

    def load_board(self, name):
        self.playing = False
        self.btn_play.configure(text="Play (Space)")
        self.board_name = name
        entry = next((e for e in self.entries if e["file"] == name), {"file": name, "title": name, "mode": 255})
        self.board_title = entry.get("title", name)
        self.var_board.set(self._label_for(entry))
        self.board = self.zip.read(name)
        if self.sim:
            self.lib.ccr_sim_destroy(self.sim)
        self.sim = self.lib.ccr_sim_create(self.board, len(self.board))
        self.lib.ccr_input_reset(self.inp)
        self.tick_acc = 0.0

    def reset(self, clear_arrows):
        self.playing = False
        self.btn_play.configure(text="Play (Space)")
        if self.sim:
            self.lib.ccr_sim_reset(self.sim, self.board, len(self.board), clear_arrows)
        self.tick_acc = 0.0

    def toggle_play(self):
        self.playing = not self.playing
        self.btn_play.configure(text="Pause (Space)" if self.playing else "Play (Space)")

    def _touch(self, x, y, phase):
        pt = CcrTouchPoint(0, float(x), float(y), phase, 1.0)
        act = CcrInputAction()
        self.lib.ccr_input_touch(self.inp, self.board, len(self.board), c.byref(pt), 1, 0.016, c.byref(act))
        if act.kind == 1:
            self.lib.ccr_sim_place_arrow(self.sim, act.node_id, act.exit_dir)
        elif act.kind == 2:
            self.lib.ccr_sim_remove_arrow(self.sim, act.node_id)
        self._play_events()

    def on_l_down(self, e):
        self.left_down = True
        self._touch(e.x, e.y, 0)

    def on_l_move(self, e):
        if self.left_down:
            self._touch(e.x, e.y, 1)

    def on_l_up(self, e):
        if self.left_down:
            self.left_down = False
            self._touch(e.x, e.y, 3)

    def on_r_move(self, e):
        if self.right_drag:
            ox, oy = self.right_drag
            self.right_drag = (e.x, e.y)
            self.lib.ccr_input_desktop(self.inp, (e.x - ox) * 0.08, -(e.y - oy) * 0.08, 0.0, 0.05)

    def on_wheel(self, e):
        self.lib.ccr_input_desktop(self.inp, 0.0, 0.0, 1.0 if e.delta > 0 else -1.0, 0.016)

    def on_key_down(self, e):
        k = e.keysym.lower()
        if k == "space":
            self.toggle_play()
        elif k == "r":
            self.reset(False)
        elif k == "c":
            self.reset(True)
        elif k in ("minus", "kp_subtract"):
            self.lib.ccr_input_desktop(self.inp, 0.0, 0.0, -1.0, 0.016)
        elif k in ("equal", "plus", "kp_add"):
            self.lib.ccr_input_desktop(self.inp, 0.0, 0.0, 1.0, 0.016)
        else:
            self.keys.add(k)

    def on_key_up(self, e):
        self.keys.discard(e.keysym.lower())

    def frame(self):
        cx = float(("d" in self.keys or "right" in self.keys) - ("a" in self.keys or "left" in self.keys))
        cy = float(("w" in self.keys or "up" in self.keys) - ("s" in self.keys or "down" in self.keys))
        if not self.left_down:
            self.lib.ccr_input_touch(self.inp, self.board, len(self.board), None, 0, 0.016, None)
        self.lib.ccr_input_desktop(self.inp, cx, cy, 0.0, 0.016)

        if self.playing and self.sim:
            self.tick_acc += 0.016
            while self.tick_acc >= 0.25:
                self.tick_acc -= 0.25
                self.lib.ccr_sim_step(self.sim, 1)
                self._play_events()

        st = CcrInputState()
        self.lib.ccr_input_state(self.inp, c.byref(st))
        if self.sim:
            interp = min(1.0, self.tick_acc / 0.25) if self.playing else 1.0
            self.lib.ccr_sim_render_ex(self.sim, self.board, len(self.board), self.buf,
                                       self.W, self.H, st.yaw, st.pitch, st.zoom,
                                       st.selected_tile, st.preview_dir, interp)
            img = Image.frombuffer("RGBA", (self.W, self.H), bytes(self.buf), "raw", "RGBA", 0, 1)
            self.photo = ImageTk.PhotoImage(img)
            if self.img_item is None:
                self.img_item = self.canvas.create_image(0, 0, anchor="nw", image=self.photo)
            else:
                self.canvas.itemconfigure(self.img_item, image=self.photo)
            ss = SimStatus()
            ex = SimExtraStatus()
            self.lib.ccr_sim_status(self.sim, c.byref(ss))
            self.lib.ccr_sim_extra_status(self.sim, c.byref(ex))
            if ss.outcome == 1:
                self._mark_solved(self.board_name, ex.stars)
                self.playing = False
                self.btn_play.configure(text="Play (Space)")
            n = self.solved.get(self.board_name, 0)
            star = ("\u2605" * n + " ") if n > 0 else ""
            bonus = f"  B={ex.bonuses_collected}/{ex.bonuses_total}" if ex.bonuses_total > 0 else ""
            outcome = {0: "RUNNING" if self.playing else "EDIT", 1: "WIN!", -1: "FAIL"}.get(ss.outcome, "?")
            self.hud.configure(text=f"[{self.edition}] {star}{self.board_title}  |  {outcome}  |  tick={ss.tick}  rescued={ss.rescued_chuchus}  dead={ss.dead_chuchus}  arrows={ss.arrows_placed}{bonus}  |  zoom={st.zoom:.2f}")
        self.root.after(16, self.frame)

    def close(self):
        if self.sim:
            self.lib.ccr_sim_destroy(self.sim)
        self.lib.ccr_input_destroy(self.inp)
        self.zip.close()
        self.root.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--edition", choices=("macos", "ios"))
    parser.add_argument("--board")
    args = parser.parse_args()
    edition = args.edition
    if not edition:
        for cand in ("macos", "ios"):
            if (WORK / "android" / cand / "boards.zip").is_file():
                edition = cand
                break
    if not edition:
        parser.error("No work/android/*/boards.zip found; run tools/build.py android <copy> --boards first.")
    app = PortablePlayer(edition, args.board)
    app.root.mainloop()


if __name__ == "__main__":
    main()
