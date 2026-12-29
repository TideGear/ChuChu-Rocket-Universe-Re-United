"""End-to-end host tests for standalone ccr-universe-server (dedicated HTTP + WebSocket server)."""
import base64
import glob
import json
import os
from pathlib import Path
import queue
import random
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from lan_protocol import Reader, encode, packet, NAMES
from lan_server import DATA, PLACE_ARROW

SERVER_EXE = ROOT / "build/test/ccr-universe-server.exe"


def _find_compiler():
    found = sorted(glob.glob(str(ROOT / "work/llvm/*/bin/clang++.exe")))
    if found:
        return found[0]
    return shutil.which("x86_64-w64-mingw32-g++") or shutil.which("g++") or shutil.which("clang++")


def build_server():
    SERVER_EXE.parent.mkdir(parents=True, exist_ok=True)
    cc = _find_compiler()
    assert cc, "No C++ compiler found to build ccr-universe-server"
    cmd = [
        cc, "-std=c++20", "-O2", "-Wall", "-Wno-misleading-indentation", "-Wno-macro-redefined",
        "-DCCR_STANDALONE_MP", "-static",
        "-I", str(ROOT / "src"),
        "-o", str(SERVER_EXE),
        str(ROOT / "src/server_main.cpp"),
        str(ROOT / "src/multiplayer.cpp"),
    ]
    if sys.platform == "win32":
        cmd.extend(["-lws2_32", "-lbcrypt"])
    else:
        cmd.append("-pthread")
    subprocess.run(cmd, check=True)


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def http_get(port: int, path: str) -> tuple[str, bytes]:
    with socket.create_connection(("127.0.0.1", port), 5) as s:
        s.settimeout(5)
        s.sendall(f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nConnection: close\r\n\r\n".encode())
        buf = b""
        while True:
            chunk = s.recv(4096)
            if not chunk:
                break
            buf += chunk
    head, _, body = buf.partition(b"\r\n\r\n")
    return head.decode("utf-8", "replace"), body


def http_post(port: int, path: str, body: bytes = b"", headers: dict | None = None) -> bytes:
    extra = "".join(f"{k}: {v}\r\n" for k, v in (headers or {}).items())
    with socket.create_connection(("127.0.0.1", port), 5) as s:
        s.settimeout(5)
        s.sendall(
            f"POST {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n{extra}Content-Length: {len(body)}\r\n\r\n".encode()
            + body
        )
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = s.recv(4096)
            if not chunk:
                raise ConnectionError("EOF before HTTP headers")
            buf += chunk
        head, _, rest = buf.partition(b"\r\n\r\n")
        cl = 0
        for ln in head.decode("latin1").split("\r\n"):
            if ln.lower().startswith("content-length:"):
                cl = int(ln.split(":", 1)[1].strip())
        while len(rest) < cl:
            chunk = s.recv(4096)
            if not chunk:
                break
            rest += chunk
    return rest[:cl]


class WsClient:
    def __init__(self, port: int, url: str, ticket: str, code: str):
        path = "/" + url.split("/", 3)[3]
        key = base64.b64encode(os.urandom(16)).decode()
        self.s = socket.create_connection(("127.0.0.1", port), 5)
        self.s.settimeout(8)
        self.s.sendall(
            f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode()
        )
        buf = b""
        while b"\r\n\r\n" not in buf:
            buf += self.s.recv(4096)
        assert buf.startswith(b"HTTP/1.1 101"), buf[:80]
        self.rx = buf.split(b"\r\n\r\n", 1)[1]
        self.code = code
        self.seen = []
        self.send("LobbyJoin", ticket, None, code, [])
        self.details = self.wait("LobbyDetails")

    def _read_exact(self, n: int) -> bytes:
        while len(self.rx) < n:
            chunk = self.s.recv(8192)
            if not chunk:
                raise EOFError("WebSocket closed")
            self.rx += chunk
        out, self.rx = self.rx[:n], self.rx[n:]
        return out

    def send_frame(self, payload: bytes, opcode: int = 2):
        mask = os.urandom(4)
        n = len(payload)
        hdr = bytes([0x80 | opcode])
        if n < 126:
            hdr += bytes([0x80 | n])
        else:
            hdr += bytes([0x80 | 126]) + struct.pack(">H", n)
        masked = bytes(payload[i] ^ mask[i % 4] for i in range(n))
        self.s.sendall(hdr + mask + masked)

    def send(self, name: str, *fields):
        self.send_frame(packet(name, *fields))

    def recv(self):
        while True:
            b0, b1 = self._read_exact(2)
            op = b0 & 0x0F
            n = b1 & 0x7F
            if n == 126:
                n = struct.unpack(">H", self._read_exact(2))[0]
            data = self._read_exact(n)
            if op == 2:
                r = Reader(data)
                msg_id = r.number() & 0xFFFFFFFF
                name = NAMES[msg_id]
                fields = r.message(name)
                self.seen.append((name, fields))
                return name, fields
            if op == 8:
                raise EOFError("Server sent close frame")

    def wait(self, target: str):
        stop = time.time() + 10
        while time.time() < stop:
            n, f = self.recv()
            if n == target:
                return f
        raise AssertionError(f"Timed out waiting for {target}")

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


class DedicatedServerTest(unittest.TestCase):
    def start_server(self, defs: Path, *extra):
        port = free_port()
        proc = subprocess.Popen(
            [str(SERVER_EXE), "--defs", str(defs), "--port", str(port), "--local-only",
             "--seconds", "1", "--per-ip", "6", "--max-rooms", "4", "--no-lan-broadcast", *extra],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1,
        )
        logs = []
        ready = threading.Event()

        def reader():
            for line in proc.stderr:
                s = line.strip()
                logs.append(s)
                if "listening on" in s:
                    ready.set()

        threading.Thread(target=reader, daemon=True).start()
        if not ready.wait(5):
            proc.terminate()
            raise AssertionError(f"Server did not start: {logs}")

        def cleanup():
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()

        self.addCleanup(cleanup)
        return port, proc, logs

    def _run_match(self, port: int, host_scores, guest_scores):
        from lan_protocol import varint
        nb = b"T:ServerHost"
        ident = varint(0) + varint(len(nb) + 1) + nb
        login_req = varint(0) + varint(len(ident)) + ident
        login_res = Reader(http_post(port, "/clientAuth/login", login_req)).message("LoginResult")
        self.assertFalse(login_res[0])
        h_auth = {"Authorization": f"Bearer {login_res[1]}"}
        create_res = Reader(http_post(port, "/gameLobby/create", headers=h_auth)).message("LobbyResult")
        self.assertFalse(create_res[0])
        _, h_url, h_tkt, code = create_res
        self.assertEqual(h_url, f"ws://127.0.0.1:{port}/battle")
        host = WsClient(port, h_url, h_tkt, code)
        self.assertEqual(host.details[2][0][1], "T:ServerHost")
        self.addCleanup(host.close)

        join_req = encode("JoinRequest", [], code)
        join_res = Reader(http_post(port, "/gameLobby/join", join_req)).message("LobbyResult")
        self.assertFalse(join_res[0])
        _, g_url, g_tkt, g_code = join_res
        self.assertEqual(g_code, code)
        guest = WsClient(port, g_url, g_tkt, code)
        self.addCleanup(guest.close)

        host.send("LobbyStartGame")
        host.wait("BattleLoad")
        guest.wait("BattleLoad")
        host.send("BattleReady")
        guest.send("BattleReady")
        host.wait("BattleStart")
        guest.wait("BattleStart")

        saw_arrow = False
        saw_bonus = False
        bonus_sent = False
        while True:
            hn, hf = host.recv()
            if hn == "BattleFinish":
                break
            if hn == "BattleServerUpdate":
                frame = hf[0]
                if frame == 2:
                    host.send("BattleClientUpdate", frame, [[0, frame + 2, PLACE_ARROW, 12, 1, 0]], [])
                    guest.send("BattleClientUpdate", frame, [[1, frame + 2, PLACE_ARROW, 20, 2, 0]], [])
                if frame == 3 and not bonus_sent:
                    bonus_sent = True
                    host.send("BattleClientUpdate", frame, [], [[0, [[0, 1], [1, 0]], frame]])
                if any(c[0] == 0 and c[2] == PLACE_ARROW for c in hf[1]):
                    saw_arrow = True
                if hf[3]:
                    saw_bonus = True
                    bkind = hf[3][0][1]
                    self.assertTrue(0 <= bkind <= 0xFFFFFFFF)
        guest.wait("BattleFinish")
        self.assertTrue(saw_arrow, "Host arrow command was not echoed")
        self.assertTrue(saw_bonus, "Bonus roulette was not scheduled")

        host.send("BattleScores", host_scores)
        guest.send("BattleScores", guest_scores)
        res = host.wait("BattleResult")
        guest.wait("BattleResult")
        self.assertTrue(res[2])

    def test_discovery_match_desync_and_hardening(self):
        port, proc, logs = self.start_server(DATA)

        # 1. GET / reflects Host header
        head, body = http_get(port, "/")
        self.assertIn("200 OK", head)
        info = json.loads(body.decode())
        self.assertEqual(info, {"code": 0, "server": f"http://127.0.0.1:{port}/"})

        # 2. Clean 2-player match with arrows & bonus
        self._run_match(port, [[0, 5], [1, 3]], [[0, 5], [1, 3]])

        # 3. Intentional score disagreement triggers DESYNC log
        self._run_match(port, [[0, 9], [1, 2]], [[0, 4], [1, 7]])
        time.sleep(0.2)
        self.assertTrue(any("DESYNC" in ln for ln in logs), f"Expected DESYNC log, got: {logs}")

        # 4. Hardening: bad HTTP, oversized WS, per-IP limit (6)
        with socket.create_connection(("127.0.0.1", port), 5) as s:
            s.sendall(b"BADMETHOD /nope HTTP/1.1\r\nHost: x\r\n\r\n")
        with socket.create_connection(("127.0.0.1", port), 5) as s:
            s.sendall(b"POST /gameLobby/join HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n")
        held = [socket.create_connection(("127.0.0.1", port), 5) for _ in range(8)]
        try:
            time.sleep(0.2)
        finally:
            for s in held:
                s.close()
        time.sleep(0.2)
        self.assertIsNone(proc.poll(), "Server crashed during hardening checks")

        # Server still handles a clean match afterwards
        self._run_match(port, [[0, 2], [1, 1]], [[0, 2], [1, 1]])

    def test_ios_definitions_tag_matches_mac(self):
        ios_defs = ROOT / "work/ipa/Payload/ChuChu.app/Data/Raw/Game Definitions/game_definitions.bytes"
        if not ios_defs.is_file():
            self.skipTest("iOS game_definitions.bytes not extracted")
        _, _, mac_logs = self.start_server(DATA)
        _, _, ios_logs = self.start_server(ios_defs)
        mac_tag = next(ln.split("tag=")[1].split(",")[0] for ln in mac_logs if "tag=" in ln)
        ios_tag = next(ln.split("tag=")[1].split(",")[0] for ln in ios_logs if "tag=" in ln)
        self.assertEqual(mac_tag, ios_tag)


if __name__ == "__main__":
    build_server()
    unittest.main(warnings="ignore")
