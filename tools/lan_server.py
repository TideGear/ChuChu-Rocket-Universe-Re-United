"""Local multiplayer for Re-United. Run with Python 3.12, no dependencies."""
import argparse
import asyncio
import base64
import hashlib
import json
import os
from pathlib import Path
import random
import secrets
import struct
import time

from lan_protocol import Reader, encode, packet
from source import DEFS, SOURCE_ERRORS, read_definitions, ruleset

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "work/game/ChuChu Rocket Universe_Data/StreamingAssets" / DEFS
PORT = 27890
STEPS = 3
FPS = 60 // STEPS
# GameModeBattle.ProcessQueue compares the gameplay ID, not CommandType.PlaceArrow (1).
PLACE_ARROW = 0xD09CD371


def ws_frame(data, opcode=2):
    size = len(data)
    length = bytes([size]) if size < 126 else struct.pack(">BH", 126, size)
    return bytes([128 | opcode]) + length + data


async def read_frame(reader):
    head, size = await reader.readexactly(2)
    if head not in (130, 136, 137, 138) or not size & 128:
        raise ValueError("expected masked binary or control frame")
    size &= 127
    if size == 126:
        size = int.from_bytes(await reader.readexactly(2), "big")
    elif size == 127:
        raise ValueError("oversized WebSocket frame")
    key = await reader.readexactly(4)
    data = await reader.readexactly(size)
    return head & 15, bytes(x ^ key[i % 4] for i, x in enumerate(data))


class Lobby:
    def __init__(self, server, code, quick=False):
        self.server = server
        self.code = code
        self.clients = {}
        self.players = {}
        self.host = 0
        self.teams = [[i, [], 1] for i in range(4)]
        self.settings = [0, 1, True]
        self.state = "open"
        self.ready = set()
        self.wins = {}
        self.task = None
        self.quick = quick
        self.round = 0

    def broadcast(self, name, *fields):
        msg = ws_frame(packet(name, *fields))
        for writer in self.clients.values():
            writer.write(msg)

    def add(self, custom, writer=None):
        i = next(i for i in range(4) if i not in self.players)
        team = next(t for t in self.teams if len(t[1]) < t[2])
        cpu = writer is None
        player = [i, ("CPU " if cpu else "Player ") + str(i+1), 1, i == self.host, custom, cpu]
        self.broadcast("LobbyPlayerJoin", player, team[0])
        self.players[i] = player
        team[1].append(i)
        if writer:
            self.clients[i] = writer
            if self.quick and len(self.clients) == 1:
                self.settings[0] = random.choice(list(self.server.packs))
                self.task = asyncio.create_task(self.auto_start())
            writer.write(ws_frame(packet("LobbyDetails", self.code, self.settings,
                                         list(self.players.values()), self.teams, 1, i)))
        print(self.code, "joined", i, "cpu" if cpu else "human")
        return i

    async def auto_start(self):
        await asyncio.sleep(10)
        if self.state == "open":
            self.load()

    def remove(self, i):
        del self.players[i]
        for team in self.teams:
            if i in team[1]:
                team[1].remove(i)
        self.broadcast("LobbyPlayerLeave", i)

    def leave(self, i):
        if i not in self.clients:
            return
        del self.clients[i]
        print(self.code, "left", i)
        if not self.clients:
            if self.task:
                self.task.cancel()
            self.server.rooms.pop(self.code, None)
            return
        if self.state == "open":
            self.remove(i)
        else:
            self.players[i][2] = 3
            self.broadcast("LobbyPlayerUpdate", self.players[i])
        if i == self.host:
            if i in self.players:
                self.players[i][3] = False
            self.host = next(iter(self.clients))
            self.players[self.host][3] = True
            self.broadcast("LobbyHostChange", self.host)
        self.advance()

    def load(self):
        self.state = "loading"
        self.ready.clear()
        if self.settings[2]:
            while len(self.players) < 4:
                self.add([])
        levels = self.server.packs[self.settings[0]]
        scene = levels[self.round % len(levels)]
        if self.server.level:
            scene = self.server.level
        self.round += 1
        print(self.code, "loading", scene)
        self.broadcast("BattleLoad", scene)

    def advance(self):
        if self.state == "loading" and self.clients.keys() <= self.ready:
            self.state = "playing"
            self.scores = {}
            self.commands = {}
            self.bonuses = {}
            self.recent = []
            self.last_bonus = -1
            self.frame = -1
            self.task = asyncio.create_task(self.play())
        if self.state == "scoring" and self.clients.keys() <= self.scores.keys():
            scores = self.scores.get(self.host, next(iter(self.scores.values())))
            if any(s != scores for s in self.scores.values()):
                print(self.code, "WARNING clients disagree on scores", self.scores)
            best = max(scores.values())
            for team, n in scores.items():
                self.wins.setdefault(team, 0)
                if n == best:
                    self.wins[team] += 1
            done = max(self.wins.values()) >= self.settings[1]
            self.broadcast("BattleResult", list(scores.items()), list(self.wins.items()), done)
            print(self.code, "result", scores, "wins", self.wins, "finished", done)
            if done:
                self.state = "finished" if self.quick else "open"
                self.wins.clear()
                for j in list(self.players):
                    if j not in self.clients:
                        self.remove(j)
            else:
                # The client reads the next scene when its results timer expires.
                self.load()

    async def play(self):
        stamp = int(time.time() * 1000)
        duration = self.server.duration
        self.start = start = stamp + 3000
        self.end = start + duration * 1000
        self.broadcast("BattleStart", stamp, start, self.end, STEPS)
        print(self.code, "start", duration)
        clock = time.monotonic() + 3
        while self.frame + 1 < (self.end - start) * FPS // 1000:
            await asyncio.sleep(max(0, clock + (self.frame + 1) / FPS - time.monotonic()))
            self.frame += 1
            self.broadcast("BattleServerUpdate", self.frame, self.commands.pop(self.frame, []),
                           start + self.frame * 1000 // FPS, self.bonuses.pop(self.frame, []),
                           list(self.clients))
        self.state = "scoring"
        self.broadcast("BattleFinish")
        print(self.code, "finish", self.frame)

    def activate(self, team, scores, target):
        # Every simulator sees the pink mouse. Schedule one common roulette
        # on the next unsent frame, never retroactively on the reported one.
        frame = self.frame + 1
        # A report from before the last roulette is a repeat. A new one is answered even while the last bonus still runs.
        if target <= self.last_bonus or not scores:
            return
        score = dict(scores).get(team, 0)
        rank = min(3, sum(n > score for _, n in scores))
        remaining = (self.end - self.start) / 1000 - frame / FPS
        choices, weights = [], []
        for bonus in self.server.bonus_defs:
            kind, _, _, enabled, _, _, odds = bonus
            if enabled and kind not in self.recent:
                row = min((row for row in odds if row[0] >= remaining), default=odds[0])
                choices.append(bonus)
                weights.append(row[1][rank])
        kind, low, high, _, pause, _, _ = random.choices(choices, weights)[0]
        rules = self.server.rules
        self.recent = (self.recent + [kind])[-rules[4]:]
        spin = round(60 * rules[3])
        effect = round(60 * random.uniform(low, high))
        self.end += round((spin + (effect if pause else 0)) * 1000 / 60)
        self.last_bonus = frame
        self.bonuses[frame] = [[team, kind, frame, spin, effect, pause, self.end]]
        print(self.code, "bonus", kind, "team", team, "frame", frame)

    def receive(self, i, name, fields):
        if name != "BattleClientUpdate":
            print(self.code, i, name, fields)
        if self.state == "open" and i == self.host:
            if name == "LobbySettingsUpdate" and fields[0]:
                pack, wins, cpu = fields[0]
                if pack in self.server.packs and 1 <= wins <= 3:
                    self.settings = fields[0]
                    self.broadcast(name, self.settings)
            elif name == "LobbyTeamUpdate":
                teams = fields[0]
                if ([t[0] for t in teams] == list(range(4))
                        and sum(t[2] for t in teams) == 4
                        and all(len(t[1]) <= t[2] <= 2 for t in teams)
                        and sorted(j for t in teams for j in t[1]) == sorted(self.players)):
                    self.teams = teams
                    self.broadcast(name, self.teams)
            elif name == "LobbyStartGame" and (self.settings[2] or len(self.clients) >= 2):
                self.load()
            elif name == "LobbyPlayerKick" and fields[0] != i and fields[0] in self.clients:
                guest = self.clients[fields[0]]
                guest.write(ws_frame(struct.pack(">H", 4001), 8))
                guest.close()
        elif name == "BattleReady" and self.state == "loading":
            self.ready.add(i)
            self.advance()
        elif name == "BattleClientUpdate" and self.state == "playing":
            _, cmds, activations = fields
            if i == self.host:
                for activation in activations:
                    self.activate(*activation)
            for cmd in cmds:
                if (cmd[0] == i and cmd[2] == PLACE_ARROW and cmd[1] <= self.frame + FPS
                        and cmd[3] < 65536 and cmd[4] < 4 and cmd[5] < STEPS):
                    cmd[1] = max(self.frame + 1, cmd[1])
                    self.commands.setdefault(cmd[1], []).append(cmd)
                    print(self.code, "arrow", cmd)
        elif name == "BattleScores" and self.state == "scoring" and fields[0]:
            self.scores[i] = dict(fields[0])
            self.advance()


class Server:
    def __init__(self, definitions, seconds=None, level=None):
        packs, self.bonus_defs, self.rules = ruleset(definitions)
        self.packs = {index: [scene for scene, _ in levels] for levels, _, index in packs}
        self.duration = seconds or self.rules[2]
        self.level = level
        self.rooms = {}
        self.tickets = {}

    def request(self, path, addr, data):
        now = time.monotonic()
        self.tickets = {k: (room, expiry) for k, (room, expiry) in self.tickets.items()
                        if expiry > now and room.code in self.rooms}
        pending = {room for room, _ in self.tickets.values()}
        self.rooms = {code: room for code, room in self.rooms.items() if room.clients or room in pending}
        print(path)
        if path == "/":
            return json.dumps({"code": 0, "server": f"http://{addr}/"}).encode()
        if path == "/clientAuth/login":
            return encode("LoginResult", None, secrets.token_hex(8))
        if path == "/matchmaking/cancel":
            return b"\x7f"
        quick = path == "/matchmaking/match"
        available = next((room for room in self.rooms.values()
                          if room.quick and room.state == "open" and len(room.clients) < 4), None)
        if quick and available:
            code = available.code
        elif path == "/gameLobby/create" or quick:
            while True:
                code = "".join(secrets.choice("ABCDEFGHJKLMNPQRSTUVWXYZ") for _ in range(4))
                if code not in self.rooms:
                    break
            self.rooms[code] = Lobby(self, code, quick)
        elif path == "/gameLobby/join":
            _, code = Reader(data).message("JoinRequest")
            if code not in self.rooms or self.rooms[code].state != "open" or len(self.rooms[code].clients) >= 4:
                return encode("LobbyResult", [1, 1, "Lobby unavailable"])
        else:
            raise ValueError("unknown request")
        token = secrets.token_hex(12)
        self.tickets[token] = self.rooms[code], now + 60
        print("lobby", code)
        url = f"ws://{addr}/battle"
        if quick:
            return encode("MatchResult", None, token, code, code, url, token)
        return encode("LobbyResult", None, url, token, code)

    async def websocket(self, reader, writer, headers):
        key = headers["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        accept = base64.b64encode(hashlib.sha1(key.encode()).digest())
        writer.write(b"HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
                     b"Upgrade: websocket\r\nSec-WebSocket-Protocol: chat\r\n"
                     b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
        room = None
        try:
            while True:
                opcode, data = await asyncio.wait_for(read_frame(reader), 20)
                if opcode == 8:
                    writer.write(ws_frame(data, 8))
                    break
                if opcode == 9:
                    writer.write(ws_frame(data, 10))
                elif opcode == 2:
                    name, fields = Reader(data).packet()
                    if room is None:
                        if name != "LobbyJoin":
                            raise ValueError("expected LobbyJoin")
                        token, _, code, custom = fields
                        lobby, expiry = self.tickets.pop(token, (None, 0))
                        if (not lobby or expiry <= time.monotonic() or self.rooms.get(code) is not lobby
                                or lobby.state != "open" or len(lobby.clients) == 4):
                            raise ValueError("invalid lobby")
                        index = lobby.add(custom, writer)
                        room = lobby
                    else:
                        room.receive(index, name, fields)
                await writer.drain()
        finally:
            if room:
                room.leave(index)

    async def handle(self, reader, writer):
        try:
            raw = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
            request, *lines = raw.decode("latin1").strip().split("\r\n")
            method, path, _ = request.split()
            headers = {k.lower(): v.strip() for k, v in (s.split(":", 1) for s in lines)}
            if method == "GET" and path == "/battle":
                await self.websocket(reader, writer, headers)
                return
            size = int(headers.get("content-length", 0))
            if method != "POST" or not 0 <= size <= 65536:
                raise ValueError("bad request")
            body = await asyncio.wait_for(reader.readexactly(size), 10)
            addr = "%s:%d" % writer.get_extra_info("sockname")[:2]
            result = self.request(path, addr, body)
            mime = "application/json" if path == "/" else "application/octet-stream"
            writer.write(f"HTTP/1.1 200 OK\r\nContent-Length: {len(result)}\r\nContent-Type: {mime}\r\nConnection: close\r\n\r\n".encode() + result)
            await writer.drain()
        except (ValueError, KeyError, asyncio.LimitOverrunError, asyncio.IncompleteReadError,
                OSError, TimeoutError) as exc:
            print("Connection closed:", exc)
        finally:
            writer.close()


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--seconds", type=int)
    parser.add_argument("--source", type=Path, default=DATA,
                        help="Mac/iOS .app, .ipa, .dmg or game_definitions.bytes (default: installed game)")
    args = parser.parse_args()
    if args.seconds is not None and args.seconds <= 0:
        parser.error("--seconds must be positive")
    try:
        server = Server(read_definitions(args.source), args.seconds)
    except SOURCE_ERRORS as exc:
        parser.error(str(exc))
    async with await asyncio.start_server(server.handle, args.bind, PORT) as listener:
        print(f"Re-United server on {args.bind}:{PORT}, PID {os.getpid()}", flush=True)
        await listener.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
