import asyncio
import io
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stdout

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from lan_protocol import Reader, encode, packet
from lan_server import DATA, DEFS, PLACE_ARROW, Server, read_frame, read_definitions
from multiplayer import local_ip
from source import inspect_source, ruleset


class Wire(unittest.TestCase):
    def test_join(self):
        raw = bytes.fromhex("80e4f5e80f000561626364020441424303010b31323733333334353536")
        name, fields = Reader(raw).packet()
        self.assertEqual((name, fields), ("LobbyJoin", ["abcd", None, "ABC", ["1273334556"]]))
        self.assertEqual(packet(name, *fields), raw)

    def test_invalid(self):
        for raw in (b"\x80" * 11, b"\x00", packet("LobbyJoin", "t")[:-1]):
            with self.assertRaises(ValueError):
                Reader(raw).packet()
        for ip in ("0.0.0.0", "8.8.8.8", "localhost", "192.168.0.1:80"):
            with self.assertRaises(ValueError):
                local_ip(ip)

    def test_different_ipa(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "Different name.IPA"
            prefix = "Payload/Renamed.app/"
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr(prefix + "Info.plist", plistlib.dumps({
                    "CFBundleIdentifier": "example.other.id", "CFBundleShortVersionString": "other"}))
                archive.writestr(prefix + "Data/Raw/" + DEFS, DATA.read_bytes())
                archive.writestr(prefix + "Data/globalgamemanagers", b"other Unity version")
                archive.writestr(prefix + "Frameworks/UnityFramework.framework/UnityFramework", b"other code")
                archive.writestr("extra.txt", "wrapper information")
            _, report, defs = inspect_source(path)
            self.assertEqual(report["server"], "supported")
            self.assertNotEqual(report["windows"], "supported")
            self.assertIn("Unrecognized", report["android_relink"])
            self.assertEqual(len(Server(defs).packs), 7)
            self.assertEqual(defs, read_definitions(path))
            with self.assertRaisesRegex(ValueError, "Unrecognized"):
                ruleset(encode("Definitions", [], [], []))


class Client:
    def __init__(self):
        self.messages = []

    def write(self, frame):
        self.messages.append(Reader(frame[4 if frame[1] == 126 else 2:]).packet())


class Session(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.out = redirect_stdout(io.StringIO())
        self.out.__enter__()
        self.addCleanup(self.out.__exit__, None, None, None)
        self.server = Server(DATA.read_bytes())
        self.addr = "127.0.0.1:27890"
        response = self.server.request("/gameLobby/create", self.addr, b"")
        _, url, token, self.code = Reader(response).message("LobbyResult")
        self.assertEqual(url, "ws://" + self.addr + "/battle")
        self.room = self.server.tickets.pop(token)[0]
        self.a, self.b = Client(), Client()
        self.room.add([], self.a)
        join = self.server.request("/gameLobby/join", self.addr, encode("JoinRequest", [], self.code))
        self.assertEqual(Reader(join).message("LobbyResult")[3], self.code)
        self.room.add([], self.b)

    async def test_host_handoff(self):
        self.room.leave(0)
        self.assertEqual(self.room.host, 1)
        self.assertEqual(self.b.messages[-1], ("LobbyHostChange", [1]))
        self.room.leave(1)
        self.assertFalse(self.server.rooms)

    async def test_battle(self):
        r = self.room
        r.receive(1, "LobbySettingsUpdate", [[1, 2, False]])
        self.assertEqual(r.settings, [0, 1, True])
        r.receive(0, "LobbySettingsUpdate", [[1, 2, False]])
        r.receive(0, "LobbyStartGame", [])
        self.assertEqual(len(r.players), 2)
        r.receive(0, "BattleReady", [])
        self.assertEqual(r.state, "loading")
        r.receive(1, "BattleReady", [])
        await asyncio.sleep(0)
        self.assertEqual(r.state, "playing")
        r.receive(1, "BattleClientUpdate", [0, [[1, 0, PLACE_ARROW, 42, 2, 0],
                                                [0, 0, PLACE_ARROW, 42, 2, 0],
                                                [1, 0, 1, 42, 2, 0]], []])
        self.assertEqual(r.commands, {0: [[1, 0, 0xD09CD371, 42, 2, 0]]})
        r.task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await r.task
        for expected in ("loading", "open"):
            r.state = "scoring"
            r.scores = {}
            r.receive(1, "BattleScores", [[[0, 3], [1, 43]]])
            self.assertEqual(r.state, "scoring")
            r.receive(0, "BattleScores", [[[0, 3], [1, 43]]])
            self.assertEqual(r.state, expected)
            self.assertEqual(self.a.messages[-1], self.b.messages[-1])
        self.assertEqual(self.a.messages[-1][0], "BattleResult")
        self.assertTrue(self.a.messages[-1][1][-1])

    async def test_quick_cpu(self):
        first = self.server.request("/matchmaking/match", self.addr, b"")
        quick = self.server.rooms[Reader(first).message("MatchResult")[2]]
        quick.add([], Client())
        second = self.server.request("/matchmaking/match", self.addr, b"")
        self.assertEqual(Reader(second).message("MatchResult")[2], quick.code)
        quick.load()
        self.assertEqual([p[5] for p in quick.players.values()], [False, True, True, True])
        quick.leave(0)

    async def test_frames(self):
        reader = asyncio.StreamReader()
        reader.feed_data(b"\x82\x82abcd" + bytes([1 ^ 97, 2 ^ 98]))
        self.assertEqual(await read_frame(reader), (2, b"\x01\x02"))
        reader.feed_data(b"\x82\x02")
        with self.assertRaises(ValueError):
            await read_frame(reader)


if __name__ == "__main__":
    unittest.main()
