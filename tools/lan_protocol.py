"""Mac 1.2.1 NetworkBuffer subset for the local multiplayer server."""
import struct

# Field numbers are zero-based positions. u = raw varint, z = zigzag,
# b = presence flag, s = UTF-8, f = little-endian float, * = array.
# Nested messages are length prefixed. Only WS packets have a message ID.
SCHEMA = {
    "Definitions": "*Pack *BonusDef Rules *Region",
    "Pack": "*Level z u",
    "Level": "s s",
    "BonusDef": "z f f b b b *Odds",
    "Odds": "u *f",
    "Rules": "u u u f u z u",
    "Region": "z s s",
    "JoinRequest": "*Ping s",
    "Ping": "s u",
    "LoginResult": "Error s z",
    "LobbyResult": "Error s s s",
    "MatchResult": "Error s s s s s",
    "Error": "z u s s z",
    "LobbyJoin": "s DevJoin s *s",
    "DevJoin": "s s",
    "LobbyDetails": "s Settings *Player *Team u u",
    "Settings": "u u b",
    "Player": "u s u b *s b",
    "Team": "u *u u",
    "LobbySettingsUpdate": "Settings",
    "LobbyTeamUpdate": "*Team",
    "LobbyPlayerJoin": "Player u",
    "LobbyPlayerUpdate": "Player",
    "LobbyPlayerLeave": "u",
    "LobbyPlayerKick": "u",
    "LobbyHostChange": "u",
    "LobbyStartGame": "",
    "BattleLoad": "s",
    "BattleReady": "",
    "BattleStart": "u u u u",
    "BattleServerUpdate": "u *Command u *Bonus *u",
    "BattleClientUpdate": "u *Command *Activate",
    "Command": "u u u u u u",
    "Activate": "u *Score u",
    "Bonus": "u u u u u b u",
    "BattleServerSynchronise": "",
    "BattleClientSynchronise": "",
    "BattleFinish": "",
    "BattleScores": "*Score",
    "Score": "u u",
    "BattleResult": "*Score *Score b",
}

IDS = {
    "LobbyJoin": -48401920, "LobbyDetails": -139057748,
    "LobbySettingsUpdate": 1410661410, "LobbyTeamUpdate": 1567066588,
    "LobbyPlayerJoin": 810135553, "LobbyPlayerUpdate": 1466872288,
    "LobbyPlayerLeave": -654059840, "LobbyPlayerKick": 810159389,
    "LobbyHostChange": 1436169166, "LobbyStartGame": -647134114,
    "BattleLoad": -248034850, "BattleReady": 906097579,
    "BattleStart": 907468394, "BattleServerUpdate": 227910372,
    "BattleClientUpdate": 1179836780, "BattleServerSynchronise": -962669764,
    "BattleClientSynchronise": 814442932, "BattleFinish": 1979757451,
    "BattleScores": -1948533991, "BattleResult": -1975193835,
}
NAMES = {v & 0xffffffff: k for k, v in IDS.items()}


def varint(n):
    if n < 0:
        n &= 0xffffffff
    out = bytearray()
    while n >= 128:
        out.append(128 | (n & 127))
        n >>= 7
    out.append(n)
    return bytes(out)


def value(kind, obj, element=False):
    if kind == "u":
        return varint(obj)
    if kind == "z":
        return varint(obj * 2 if obj >= 0 else -obj * 2 - 1)
    if kind == "b":
        return b""
    if kind == "s":
        data = obj.encode()
        return varint(len(data) + 1) + data
    if kind == "f":
        return struct.pack("<f", obj)
    if kind.startswith("*"):
        return varint(len(obj)) + b"".join(value(kind[1:], x, True) for x in obj)
    data = encode(kind, *obj)
    # A message in an array reserves zero for null. A single message
    # already distinguishes null by omitting the field altogether.
    return varint(len(data) + element) + data


def encode(name, *fields):
    types = SCHEMA[name].split()
    return b"".join(varint(i) + value(types[i], x) for i, x in enumerate(fields)
                    if x is not None and x is not False)


def packet(name, *fields):
    return varint(IDS[name]) + encode(name, *fields)


class Reader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def take(self, n):
        start = self.pos
        self.pos += n
        if n < 0 or self.pos > len(self.data):
            raise ValueError("truncated field")
        return self.data[start:self.pos]

    def number(self):
        n = 0
        for shift in range(0, 64, 7):
            x = self.take(1)[0]
            n |= (x & 127) << shift
            if x < 128:
                return n
        raise ValueError("oversized varint")

    def value(self, kind, element=False):
        if kind == "u":
            return self.number()
        if kind == "z":
            n = self.number()
            return (n >> 1) ^ -(n & 1)
        if kind == "b":
            return True
        if kind == "s":
            n = self.number()
            return self.take(n - 1).decode() if n else None
        if kind == "f":
            return struct.unpack("<f", self.take(4))[0]
        if kind.startswith("*"):
            count = self.number()
            if count > 1024:
                raise ValueError("oversized array")
            return [self.value(kind[1:], True) for _ in range(count)]
        return Reader(self.take(self.number() - element)).message(kind)

    def message(self, name):
        kinds = SCHEMA[name].split()
        fields = [[] if k.startswith("*") else False if k == "b" else
                  0 if k in ("u", "z", "f") else None for k in kinds]
        while self.pos < len(self.data):
            i = self.number()
            if i >= len(kinds):
                raise ValueError(f"unknown {name} field {i}")
            fields[i] = self.value(kinds[i])
        return fields

    def packet(self):
        name = NAMES.get(self.number())
        if not name:
            raise ValueError("unknown message")
        return name, self.message(name)
