"""Drives src/multiplayer.cpp (the lobby server built into the game) on loopback, with a fake UPnP router. No game, no real network."""
import base64
import glob
import hashlib
import hmac
import http.server
import os
from pathlib import Path
import queue
import random
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from lan_protocol import Reader, encode, packet
from lan_server import DATA, PLACE_ARROW
from source import read_definitions, ruleset

HOST = ROOT / "build/test/mp_host.exe"
OFF, OPENING, READY, MANUAL, BLOCKED, FAILED = range(6)


def build():
    bin_dir = glob.glob(str(ROOT / "work/llvm/*/bin"))[0]
    subprocess.run([bin_dir + "/clang++.exe", "-std=c++20", "-O2", "-Wall", "-Wno-misleading-indentation", "-Wno-macro-redefined", "-DCCR_TEST", "-static",
                    "-o", HOST, ROOT / "tests/mp_host.cpp", ROOT / "src/multiplayer.cpp", "-lws2_32", "-lbcrypt", "-lwinmm"], check=True)


class Router:
    """An Internet Gateway Device: SSDP, description, and the three SOAP actions."""
    def __init__(self, ip="127.0.0.1", refuse=0):
        self.ip, self.refuse, self.maps, self.log = ip, refuse, {}, []
        router = self

        class Page(http.server.BaseHTTPRequestHandler):
            def answer(self, code, body):
                self.send_response(code)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body.encode())

            def do_GET(self):
                self.answer(200, "<root><serviceList><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
                                 "<serviceId>x</serviceId><controlURL>/ctl</controlURL></service></serviceList></root>")

            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"])).decode()
                action = self.headers["SOAPAction"].strip('"').split("#")[1]
                f = dict(re.findall(r"<(New\w+)>([^<]*)</", body))
                router.log.append((action, f))
                if action == "GetExternalIPAddress":
                    return self.answer(200, f"<NewExternalIPAddress>{router.ip}</NewExternalIPAddress>")
                if action == "AddPortMapping":
                    if router.refuse and not (router.refuse == 725 and f["NewLeaseDuration"] == "0"):
                        return self.answer(500, f"<errorCode>{router.refuse}</errorCode>")
                    router.maps[int(f["NewExternalPort"])] = f
                elif action == "DeletePortMapping":
                    router.maps.pop(int(f["NewExternalPort"]), None)
                self.answer(200, "<ok/>")

            def log_message(self, *_):
                pass
        self.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
        threading.Thread(target=self.web.serve_forever, daemon=True).start()
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", 0))
        self.port = self.udp.getsockname()[1]
        threading.Thread(target=self.ssdp, daemon=True).start()

    def ssdp(self):
        try:
            while True:
                _, who = self.udp.recvfrom(2048)
                self.udp.sendto(f"HTTP/1.1 200 OK\r\nST: x\r\nLocation: http://127.0.0.1:{self.web.server_port}/d.xml\r\n\r\n".encode(), who)
        except OSError:
            pass

    def close(self):
        self.web.shutdown()
        self.web.server_close()
        self.udp.close()


class PC:
    """One player's copy of the network layer."""
    def __init__(self, seconds=1, **env):
        self.p = subprocess.Popen([HOST], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
                                  env={**os.environ, "CCR_NET_LOOPBACK": "1", "CCR_DEFS": str(DATA), "CCR_SECONDS": str(seconds), **env})
        self.q, self.log = queue.Queue(), []
        threading.Thread(target=self.read, daemon=True).start()
        self.port = int(self.q.get(timeout=5)[5:])

    def read(self):
        for line in self.p.stdout:
            self.log.append(line.strip()) if line.startswith("log ") else self.q.put(line.strip())

    def ask(self, line):
        self.p.stdin.write(line + "\n")
        return self.q.get(timeout=5).partition(" ")[2] if line.split()[0] in ("state", "invite", "accept", "host_left", "incompatible") else None

    def until(self, state, limit=8):
        stop = time.time() + limit
        while time.time() < stop:
            if (s := int(self.ask("state"))) == state:
                return
            time.sleep(0.05)
        raise AssertionError(f"state {s}, wanted {state}: {self.log}")

    def post(self, path, body=b"", headers=None):
        extra = "".join(f"{k}: {v}\r\n" for k, v in (headers or {}).items())
        with socket.create_connection(("127.0.0.1", self.port), 5) as s:
            s.settimeout(12)
            s.sendall(f"POST {path} HTTP/1.1\r\nHost: x\r\n{extra}Content-Length: {len(body)}\r\n\r\n".encode() + body)
            data = b""
            while chunk := s.recv(4096):
                data += chunk
        return data.split(b"\r\n\r\n", 1)[1]

    def login(self, player_name):
        from lan_protocol import varint
        nb = player_name.encode()
        ident = varint(0) + varint(len(nb) + 1) + nb
        body = varint(0) + varint(len(ident)) + ident
        err, tok, _ = Reader(self.post("/clientAuth/login", body)).message("LoginResult")
        assert not err, err
        return tok

    def create(self, headers=None):
        _, url, token, code = Reader(self.post("/gameLobby/create", headers=headers)).message("LobbyResult")
        return Player(self, url, token, code)

    def join(self, code, headers=None):
        error, url, token, code = Reader(self.post("/gameLobby/join", encode("JoinRequest", [], code), headers=headers)).message("LobbyResult")
        self.error = error and error[4]                                          # the game's text for it
        return None if error else Player(self, url, token, code)

    def quick(self):
        _, token, _, code, url, _ = Reader(self.post("/matchmaking/match", encode("JoinRequest", [], None))).message("MatchResult")
        return Player(self, url, token, code)

    def close(self):
        self.p.kill()
        self.p.wait()
        self.p.stdin.close()


class Player:
    """What the game does with an admitted player: a WebSocket and the lobby messages."""
    def __init__(self, pc, url, token, code):
        self.code, self.seen, self.buf = code, [], b""
        assert url.startswith(f"ws://127.0.0.1:{pc.port}/"), url                    # the game must only ever be sent to its own PC
        self.s = socket.create_connection(("127.0.0.1", pc.port), 5)
        self.s.settimeout(8)
        key = base64.b64encode(os.urandom(16))
        self.s.sendall(b"GET /" + url.split("/", 3)[3].encode() + b" HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nSec-WebSocket-Key: " + key + b"\r\n\r\n")
        while b"\r\n\r\n" not in self.buf:
            self.more()
        head, self.buf = self.buf.split(b"\r\n\r\n", 1)
        assert base64.b64encode(hashlib.sha1(key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()) in head, head
        self.send("LobbyJoin", token, None, code, ["1234"])
        self.details = self.wait("LobbyDetails")
        self.index = self.details[5]

    def more(self):
        data = self.s.recv(65536)
        if not data:
            raise EOFError
        self.buf += data

    def frame(self, data, op=2):
        mask = os.urandom(4)
        size = bytes([128 | len(data)]) if len(data) < 126 else struct.pack(">BH", 254, len(data))
        self.s.sendall(bytes([128 | op]) + size + mask + bytes(x ^ mask[i % 4] for i, x in enumerate(data)))

    def send(self, name, *fields):
        self.frame(packet(name, *fields))

    def next(self):
        while True:
            if len(self.buf) >= 2:
                n, p = self.buf[1], 2
                if n == 126 and len(self.buf) >= 4:
                    n, p = int.from_bytes(self.buf[2:4], "big"), 4
                if n != 126 and len(self.buf) >= p + n or p == 4 and len(self.buf) >= p + n:
                    op, data, self.buf = self.buf[0] & 15, self.buf[p:p + n], self.buf[p + n:]
                    if op == 2:
                        return Reader(data).packet()
                    return op, data
            self.more()

    def wait(self, name):
        while True:
            got, fields = self.next()
            self.seen.append((got, fields))
            if got == name:
                return fields


class Multiplayer(unittest.TestCase):
    def test_saved_name_and_server_in_a_folder_with_accents(self):
        def ask(pc, line):
            pc.p.stdin.buffer.write((line + "\n").encode())
            pc.p.stdin.buffer.flush()
            return pc.q.get(timeout=5)

        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "J\u00f6rg \u0141ukasz \u65e5\u672c"
            folder.mkdir()
            pc = self.pc()
            self.assertEqual(ask(pc, f"dir {folder}"), "saved |")
            self.assertEqual(ask(pc, "name Captain Neko"), "name 1")
            self.assertEqual(ask(pc, "server 192.0.2.7:27890"), "server 1")
            self.assertEqual((folder / "player_name.txt").read_text().strip(), "Captain Neko")
            again = self.pc()
            self.assertEqual(ask(again, f"dir {folder}"), "saved Captain Neko|192.0.2.7:27890")
            ask(again, "name ")
            ask(again, "server ")
            self.assertEqual(list(folder.iterdir()), [])

    def pc(self, **k):
        pc = PC(**k)
        self.addCleanup(pc.close)
        return pc

    def play(self, a, b, wins=1):
        """A whole match between the host and one guest, with an arrow from each."""
        a.send("LobbySettingsUpdate", [1, wins, False])
        self.assertEqual(b.wait("LobbySettingsUpdate"), [[1, wins, False]])
        a.send("LobbyStartGame")
        for turn in range(wins):
            scenes = [p.wait("BattleLoad")[0] for p in (a, b)]
            self.assertEqual(scenes[0], scenes[1])
            a.send("BattleReady")
            b.send("BattleReady")
            self.assertEqual(a.wait("BattleStart"), b.wait("BattleStart"))
            for p in (a, b):
                p.seen = []
                p.send("BattleClientUpdate", 0, [[p.index, 5, PLACE_ARROW, 40 + p.index, 2, 0], [1 - p.index, 5, PLACE_ARROW, 9, 2, 0]], [])
            a.send("BattleClientUpdate", 0, [], [[0, [[0, 1], [1, 2]], 0]])
            b.send("BattleClientUpdate", 0, [], [[0, [[0, 1], [1, 2]], 0]])  # the same mouse, seen by the other player: no second bonus
            while not (update := a.wait("BattleServerUpdate"))[3]:
                pass
            # Another mouse while that bonus still runs. Without an answer the wheel stays on the screen.
            for p in (a, b):
                p.send("BattleClientUpdate", update[0], [], [[1, [[0, 1], [1, 2]], update[0] + 1]])
            seen = []
            for p in (a, b):
                p.wait("BattleFinish")
                seen.append([f for n, f in p.seen if n == "BattleServerUpdate"])
            self.assertEqual(seen[0], seen[1])
            self.assertEqual([f[0] for f in seen[0]], list(range(len(seen[0]))))
            self.assertEqual(sorted(c[3] for f in seen[0] for c in f[1]), [40 + a.index, 40 + b.index])
            sent_bonuses = [bon for f in seen[0] for bon in f[3]]
            self.assertEqual([bon[0] for bon in sent_bonuses], [0, 1])           # one roulette for each mouse
            valid_bonus_kinds = {bon[0] & 0xffffffff for bon in ruleset(read_definitions(DATA))[1]}
            self.assertGreaterEqual(sent_bonuses[0][1], 0)
            self.assertLessEqual(sent_bonuses[0][1], 0xffffffff)                 # must be 32-bit unsigned, not sign-extended 64-bit
            self.assertIn(sent_bonuses[0][1], valid_bonus_kinds)
            b.send("BattleScores", [[0, 3], [1, 43]])
            a.send("BattleScores", [[0, 3], [1, 43]])
            results = [p.wait("BattleResult") for p in (a, b)]
            self.assertEqual(results[0], results[1])
            self.assertEqual(results[0], [[[0, 3], [1, 43]], [[0, 0], [1, turn + 1]], turn + 1 == wins])

    def test_same_wire_format(self):
        host = self.pc().create()
        self.assertEqual(host.details[1:3], [[0, 1, True], [[0, "Player 1", 1, True, ["1234"], False]]])
        self.assertEqual([t[2] for t in host.details[3]], [1] * 4)

    def test_custom_player_names(self):
        host_pc, guest_pc = self.pc(), self.pc()
        h_tok = host_pc.login("T:Alice")
        g_tok = guest_pc.login("T:Bob")
        host = host_pc.create(headers={"Authorization": f"Bearer {h_tok}"})
        guest = guest_pc.join(host.code, headers={"Authorization": f"Bearer {g_tok}"})
        self.assertEqual([p[1] for p in host.details[2]], ["T:Alice"])
        self.assertEqual([p[1] for p in guest.details[2]], ["T:Alice", "T:Bob"])

    def test_host_left_notice(self):
        host_pc, guest_pc = self.pc(), self.pc()
        host = host_pc.create()
        guest = guest_pc.join(host.code)
        self.assertIsNotNone(guest)
        host_pc.close()
        op, payload = guest.next()
        self.assertEqual((op, payload), (8, b"\x0f\xa0"))
        self.assertEqual(guest_pc.ask("host_left"), "1")
        self.assertEqual(guest_pc.ask("host_left"), "0")

    def test_lan_match(self):
        host = self.pc().create()
        guest = self.pc().join(host.code)
        self.assertEqual(guest.index, 1)
        self.assertEqual(host.wait("LobbyPlayerJoin")[0][0], 1)
        self.play(host, guest, wins=2)

    def test_lobby(self):
        a = self.pc()
        host = a.create()
        b = self.pc()
        guest, third = b.join(host.code), b.join(host.code)
        fourth = a.join(host.code)
        self.assertEqual(fourth.index, 3)
        self.assertIsNone(b.join(host.code))                                     # four is full
        self.assertEqual(b.error, 1561264431)
        self.assertIsNone(b.join("QQQQ"))
        self.assertEqual(b.error, 164390303)
        self.assertEqual(b.ask("incompatible"), "0")
        self.assertIsNone(b.join("../x"))
        teams = [[0, [0, 1], 2], [1, [2, 3], 2], [2, [], 0], [3, [], 0]]
        guest.send("LobbyTeamUpdate", [[0, [3, 2, 1, 0], 4], *teams[1:]])
        host.send("LobbyTeamUpdate", [[0, [0, 1, 2], 2], *teams[1:]])
        host.send("LobbyTeamUpdate", teams)
        self.assertEqual(guest.wait("LobbyTeamUpdate")[0], teams)                # neither bad one was used
        host.send("LobbyPlayerKick", 2)
        with self.assertRaises(EOFError):
            while True:
                third.next()
        self.assertEqual(guest.wait("LobbyPlayerLeave"), [2])
        host.s.close()
        self.assertEqual(guest.wait("LobbyHostChange"), [1])

    def test_quick_match(self):
        first = self.pc().quick()
        second = self.pc().quick()
        self.assertEqual((first.code, second.index), (second.code, 1))
        self.assertEqual(self.pc().join(first.code).index, 2)

    def test_cpu_fill_and_leaving(self):
        host = self.pc().create()
        guest = self.pc().join(host.code)
        host.send("LobbyStartGame")
        guest.wait("BattleLoad")
        self.assertEqual(sum(1 for n, f in guest.seen if n == "LobbyPlayerJoin" and f[0][5]), 2)
        host.send("BattleReady")
        guest.s.close()                                                          # leaving while loading must not hold the others up
        self.assertEqual(len(host.wait("BattleStart")), 4)

    def test_other_version(self):
        other = ROOT / "work/t/other.bytes"
        other.parent.mkdir(parents=True, exist_ok=True)
        fields = Reader(DATA.read_bytes()).message("Definitions")
        rules = list(fields[2])
        rules[2] = rules[2] + 10  # mutate actual round duration so canonical gameplay tag differs
        other.write_bytes(encode("Definitions", fields[0], fields[1], rules, fields[3]))
        self.addCleanup(other.unlink)
        host = self.pc().create()
        guest = self.pc(CCR_DEFS=str(other))
        self.assertIsNone(guest.join(host.code))
        self.assertEqual(guest.ask("incompatible"), "1")
        self.assertEqual(guest.ask("incompatible"), "0")

    def test_cross_edition_mac_ios(self):
        ios_defs = ROOT / "work/ipa/Payload/ChuChu.app/Data/Raw/Game Definitions/game_definitions.bytes"
        if not ios_defs.is_file():
            self.skipTest("iOS game_definitions.bytes not extracted")
        host_pc = self.pc()
        guest_pc = self.pc(CCR_DEFS=str(ios_defs))
        host = host_pc.create()
        guest = guest_pc.join(host.code)
        self.assertIsNotNone(guest, f"iOS 1.3.0 guest refused by Mac 1.2.1 host: host={host_pc.log} guest={guest_pc.log}")
        self.play(host, guest)

    def test_online(self):
        router = Router()
        self.addCleanup(router.close)
        a, b = self.pc(CCR_SSDP=str(router.port)), self.pc(CCR_NO_LAN="1")
        host = a.create()
        self.assertEqual(a.ask("invite " + host.code), "")
        a.ask("online")
        a.until(READY)
        self.assertEqual({p: (m["NewInternalPort"], m["NewInternalClient"], m["NewLeaseDuration"]) for p, m in router.maps.items()}, {27891: ("27891", "127.0.0.1", "3600")})
        invite = a.ask("invite " + host.code)
        self.assertRegex(invite, r"^[A-Z]{4}(-[0-9A-Z]{6}){4}$")
        self.assertIsNone(b.join(host.code))                                     # the letters alone are not enough
        swapped = invite[:-1] + ("A" if invite[-1] != "A" else "B")
        self.assertEqual(b.ask("accept " + swapped), "")
        self.assertEqual(b.ask(f"accept Join my game! The game code is: {invite.lower()}."), host.code)
        guest = b.join(host.code)
        self.play(host, guest)

        # Strangers on the open port: no key, a wrong key, and a replayed answer.
        for answer in (b"POST /gameLobby/join HTTP/1.1\r\n\r\n" + b" " * 32, hmac.digest(b"x" * 8, b"ccr-join", "sha256")):
            with socket.create_connection(("127.0.0.1", 27891), 5) as s:
                self.assertEqual(len(s.recv(20)), 20)
                s.sendall(answer)
                s.settimeout(3)
                try:
                    self.assertEqual(s.recv(100), b"")
                except ConnectionResetError:
                    pass
        host.s.close()
        guest.s.close()
        a.until(OFF)                                                             # leaving the lobby closes the port again
        time.sleep(0.5)
        self.assertEqual(router.maps, {})
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", 27891), 3)

    def test_router_answers(self):
        for ip, refuse, state in (("100.72.1.1", 0, BLOCKED), ("192.168.1.5", 0, BLOCKED), ("127.0.0.1", 718, MANUAL), ("127.0.0.1", 725, READY)):
            with self.subTest(ip=ip, refuse=refuse):
                router = Router(ip, refuse)
                a = PC(CCR_SSDP=str(router.port))
                try:
                    host = a.create()  # held open: an empty lobby goes offline
                    a.ask("online")
                    a.until(state)
                finally:
                    a.close()
                    router.close()

    def test_plain_codes(self):
        a = self.pc()
        self.assertEqual(a.ask("accept Join my game on ChuChu Rocket! Universe! The game code is: YVGG"), "YVGG")
        self.assertEqual(a.ask("accept come join my game"), "")

    def test_junk(self):
        router = Router()
        self.addCleanup(router.close)
        a = self.pc(CCR_SSDP=str(router.port))
        host = a.create()
        a.ask("online")
        a.until(READY)
        rnd = random.Random(1)
        for i in range(150):
            with socket.create_connection(("127.0.0.1", rnd.choice((a.port, 27890, 27891))), 5) as s:
                body = rnd.randbytes(rnd.choice((0, 3, 60, 600)))
                head = rnd.choice((b"", b"GET /battle HTTP/1.1\r\nSec-WebSocket-Key: a\r\n\r\n", b"POST /gameLobby/join HTTP/1.1\r\nContent-Length: %d\r\n\r\n" % rnd.choice((len(body), -1, 1 << 40))))
                try:
                    s.sendall(head + body)
                except OSError:
                    pass
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        for i in range(50):
            udp.sendto(rnd.choice((b"", b"CCR?")) + rnd.randbytes(21), ("127.0.0.1", 27890))
        udp.close()
        for i in range(200):                                                     # junk inside a real message, from an admitted guest
            guest = a.join(host.code) if i % 20 == 0 else guest
            good = bytearray(packet("BattleClientUpdate", 0, [[1, 5, PLACE_ARROW, 40, 2, 0]], [[0, [[0, 1]], 0]]))
            good[rnd.randrange(len(good))] = rnd.randrange(256)
            try:
                guest.frame(bytes(good))
            except OSError:
                pass
            if i % 20 == 19:
                guest.s.close()
        time.sleep(0.3)
        self.assertIsNone(a.p.poll())
        self.play(host, self.pc().join(host.code))


if __name__ == "__main__":
    build()
    unittest.main(warnings="ignore")
