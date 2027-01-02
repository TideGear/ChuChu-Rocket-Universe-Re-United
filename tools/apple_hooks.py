"""Let our companion library take over a few functions of the iPhone and Mac game.

Neither system lets a program change its own code while it runs (iPhone) or does so reliably (Mac), so the branches are written
here, before the app is signed. Each listed place jumps to a small stub, and the stub jumps to the address that the companion
library stores in a slot in the game's data. An empty slot runs the original code.

The free space in front of the first section holds, in this order: MAGIC, the number of hooks, a pair of 32-bit offsets for each
(the hooked place and its slot) and the stubs. src/apple/rt_apple.cpp reads the same table.
"""
from __future__ import annotations

import hashlib
from pathlib import Path
import struct

MAGIC = b"CCR-REUNITED-1\0\0"

# iOS 1.3.0 UnityFramework. "entry": a function that is replaced. "call": a branch whose target is replaced.
IOS = {
    "sha256": "a9ad903fffd248e17c7e4c9648b89a95425f9b4bd7bd83624a8d7eca88d3665f",
    "arch": "arm64",
    "cave": (0x6C00, 0x6EC0),
    "slots": (0x226F800, 0x2270000),
    "hooks": [
        (0xD15AC8, "entry"),   # HLGetAccountId
        (0xD15C20, "entry"),   # HLLoginInitialise
        (0xD16308, "entry"),   # HLRequestLogin
        (0xD164A0, "entry"),   # HLIsLoggedIn
        (0xD164B4, "entry"),   # HLIsMultiplayerRestricted
        (0xD164FC, "entry"),   # HLIsLoginBusy
        (0xD16508, "entry"),   # HLIsUnderage
        (0xD16550, "entry"),   # HLGetAccountNickname
        (0xD16604, "entry"),   # HLLoadAccountPlayerNames
        (0xD168CC, "entry"),   # HLGetAchievementsLoaded
        (0xD168D8, "entry"),   # HLGetAchievementProgress
        (0xD16AF0, "entry"),   # HLReportAchievement
        (0xD18BA8, "entry"),   # ShowGameCenter
        (0xD776C4, "call"),    # SettingsPage.Action_OnBack -> StateMachine.SetState
        (0xE0DEF8, "entry"),   # GameCenterAccessPointWrapper.Awake
        (0xE38970, "call"),    # GameRuntimeManager.OnGameResult -> MetagameManager.StoreGameResult
    ],
    # (place, original code, new code). SEGA's "Use of Data" page asks about a service that is gone, so Multiplayer opens without it:
    # LegalPlugin.RunLegalFlowCoroutine goes straight to "access granted".
    "edits": [(0xDCC7B0, "558500d0", "31000014")],
}

# Mac 1.2.1 GameAssembly.dylib. Everything else there is reached through pointers the library can fill in by itself.
MAC = {
    "sha256": "51b8f326b3772ab12bd591bb9e3033e68dcac68ea23226853fccdc1fbf0dcffd",
    "arch": "x86_64",
    "cave": (0xD40, 0xE90),
    "slots": (0x1AE1C00, 0x1AE2000),
    "hooks": [
        (0x2C77D1, "call"),    # SettingsPage.Action_OnBack -> StateMachine.SetState
    ],
    "edits": [(0x334BE5, "4c8d", "ebd8")],     # the same as on iPhone
}


def _sext(v: int, bits: int) -> int:
    return v - (1 << bits) if v >> (bits - 1) else v


def _a64_b(src: int, dst: int) -> int:
    d = dst - src
    if d % 4 or not -(1 << 27) <= d < (1 << 27):
        raise ValueError(f"branch out of range: {src:#x} -> {dst:#x}")
    return 0x14000000 | (d >> 2) & 0x3FFFFFF


def _a64_adrp(reg: int, pc: int, page: int) -> int:
    d = (page >> 12) - (pc >> 12)
    if not -(1 << 20) <= d < (1 << 20):
        raise ValueError(f"adrp out of range: {pc:#x} -> {page:#x}")
    return 0x90000000 | (d & 3) << 29 | (d >> 2 & 0x7FFFF) << 5 | reg


def _arm64_stub(buf: bytes, site: int, kind: str, slot: int, at: int) -> tuple[bytes, bytes]:
    first = struct.unpack_from("<I", buf, site)[0]
    words = [
        _a64_adrp(16, at, slot & ~0xFFF),
        0xF9400210 | (slot & 0xFFF) >> 3 << 10,   # ldr x16, [x16, #slot]
        0xB4000050,                               # cbz x16, +8
        0xD61F0200,                               # br x16
    ]
    if kind == "call":
        if first >> 26 not in (5, 37):
            raise ValueError(f"no branch at {site:#x}: {first:#010x}")
        words.append(_a64_b(at + 16, site + _sext(first & 0x3FFFFFF, 26) * 4))
        new = first & 0xFC000000 | _a64_b(site, at) & 0x3FFFFFF
    else:
        if first & 0x9F000000 == 0x90000000:      # adrp: aim it at the same page from its new place
            page = (site & ~0xFFF) + (_sext((first >> 5 & 0x7FFFF) << 2 | first >> 29 & 3, 21) << 12)
            first = _a64_adrp(first & 31, at + 16, page)
        elif first & 0xFFC07FFF not in (0xA9807BFD, 0xA9807BE0) and first & 0xFF8003FF != 0xD10003FF and first & 0xFFC003E0 != 0xA98003E0:
            # "sub sp, sp, #n" and "stp a, b, [sp, #-n]!" work anywhere
            raise ValueError(f"cannot move the first instruction at {site:#x}: {first:#010x}")
        words += [first, _a64_b(at + 20, site + 4)]
        new = _a64_b(site, at)
    return struct.pack("<I", new), struct.pack(f"<{len(words)}I", *words)


def _x64_stub(buf: bytes, site: int, kind: str, slot: int, at: int) -> tuple[bytes, bytes]:
    op = buf[site]
    if kind != "call" or op not in (0xE8, 0xE9):
        raise ValueError(f"no near call or jump at {site:#x}")
    target = site + 5 + struct.unpack_from("<i", buf, site + 1)[0]
    stub = b"\x4c\x8b\x1d" + struct.pack("<i", slot - (at + 7))      # mov r11, [rip + slot]
    stub += b"\x4d\x85\xdb\x74\x03\x41\xff\xe3"                      # test r11, r11; jz +3; jmp r11
    stub += b"\xe9" + struct.pack("<i", target - (at + 20))
    return bytes([op]) + struct.pack("<i", at - (site + 5)), stub


def install(binary: Path, game: dict, original_sha256: str) -> dict:
    """Write the hooks into a staged copy. original_sha256 is the hash of the untouched file it was copied from."""
    if original_sha256 != game["sha256"]:
        print(f"WARNING: {binary.name} is not the known version: no in-game menus or achievements will be added.")
        return {"installed": False, "hooks": 0}
    buf = bytearray(binary.read_bytes())
    lo, hi = game["cave"]
    cmds_end = 32 + struct.unpack_from("<I", buf, 20)[0]
    if buf[lo : lo + len(MAGIC)] == MAGIC:
        return {"installed": True, "hooks": struct.unpack_from("<I", buf, lo + 16)[0]}
    if cmds_end > lo or any(buf[lo:hi]):
        raise ValueError(f"{binary.name}: the space for the hooks is in use")
    hooks = game["hooks"]
    table = bytearray(MAGIC + struct.pack("<2I", len(hooks), 0))
    at = (lo + len(table) + 8 * len(hooks) + 15) & ~15
    make = _arm64_stub if game["arch"] == "arm64" else _x64_stub
    for i, (site, kind) in enumerate(hooks):
        slot = game["slots"][0] + 8 * i
        if slot + 8 > game["slots"][1]:
            raise ValueError("too many hooks")
        branch, stub = make(buf, site, kind, slot, at)
        if at + len(stub) > hi:
            raise ValueError(f"{binary.name}: the hooks do not fit")
        buf[at : at + len(stub)] = stub
        buf[site : site + len(branch)] = branch
        table += struct.pack("<2I", site, slot)
        at = (at + len(stub) + 3) & ~3
    buf[lo : lo + len(table)] = table
    for place, old, new in ((p, bytes.fromhex(a), bytes.fromhex(b)) for p, a, b in game["edits"]):
        if buf[place : place + len(old)] != old:
            raise ValueError(f"{binary.name}: unexpected code at {place:#x}")
        buf[place : place + len(new)] = new
    binary.write_bytes(buf)
    return {"installed": True, "hooks": len(hooks)}


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()
