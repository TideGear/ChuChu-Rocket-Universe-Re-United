"""Find scripts in a Mac disk image that weaken the Mac's protection, and make the image safe.

Some copies of the game come with a "repair" script beside the app that asks for the administrator password and turns off
Gatekeeper, the Mac's check of every program, for the whole computer. The game does not need it. Nothing in an image is ever run
here. Making an image safe replaces the text of such a script with a harmless note. Every other byte of every file stays the same.
"""
import argparse
import filecmp
import hashlib
import mmap
import os
from pathlib import Path
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

# What a game's disk image has no reason to do.
HARMFUL = {
    "turns off Gatekeeper, the Mac's check of every program": rb"spctl\s+--?(?:master|global)-disable",
    "turns off the Mac's system protection": rb"csrutil\s+disable",
    "downloads a program and runs it": rb"(?:curl|wget)[^\n|]*\|\s*(?:sudo\s+)?(?:ba|z)?sh\b",
    "runs hidden commands": rb"base64\s+(?:-d|-D|--decode)[^\n]*\|\s*(?:ba|z)?sh\b",
    "installs a program that starts by itself": rb"Library/Launch(?:Agents|Daemons)|launchctl\s+(?:load|bootstrap)",
}
NOTE = (b"#!/bin/bash\n# ChuChu Rocket! Universe Re-United replaced the script that was here. It lowered the protection of the whole Mac.\n"
        b"echo 'This script was removed because it was not safe. The game does not need it.'\nexit 0\n")
MAX_SCRIPT = 1 << 20
SECTOR = 512


class UnsafeImage(ValueError):
    def __init__(self, path, found):
        self.path, self.found = path, found
        reasons = "; ".join(sorted({reason for _, reason, _ in found}))
        super().__init__(f"{path.name} contains a script that is not safe: it {reasons}. The script has not been run, and the game does "
                         "not need it. Re-United can make this disk image safe and still use it.")


def sevenzip():
    exe = os.getenv("SEVENZIP", "C:/Program Files/7-Zip/7z.exe")
    if not Path(exe).is_file():
        raise ValueError("Install 7-Zip or set SEVENZIP to the path to 7z.exe.")
    return exe


def unpack(path, dest, *options):
    return subprocess.call([sevenzip(), "x", "-y", "-o" + str(dest), str(path.resolve()), *options],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def scan(path):
    """[(name, what it does, its bytes)] for each harmful script beside the app."""
    from source import long_path
    found = []
    with tempfile.TemporaryDirectory(dir=long_path(path.resolve().parent) if os.access(path.parent, os.W_OK) else None) as tmp:
        dest = Path(tmp) / "beside"
        # Links, such as the one to Applications, can make 7-Zip report a warning. The setup itself checks the whole image.
        if unpack(path, dest, "-xr!*.app", "-xr!.journal") > 1:
            raise ValueError("Could not unpack this disk image. It may be damaged or not a Mac disk image, or the drive may be full.")
        for parent, _, names in os.walk(dest):
            for name in names:
                file = Path(parent) / name
                if ":" in name or file.is_symlink() or not file.is_file() or file.stat().st_size > MAX_SCRIPT:
                    continue
                data = file.read_bytes()
                reason = next((why for why, rule in HARMFUL.items() if re.search(rule, data)), None)
                if reason:
                    found.append((name, reason, data))
    return found


def check(path):
    """Raise UnsafeImage if the disk image needs to be made safe first."""
    found = scan(path)
    if found:
        raise UnsafeImage(path, found)


def note(size):
    return NOTE + b"\n" * (size - len(NOTE)) if size >= len(NOTE) else b"\n" * size


def crc_field(blob, at, value=None):
    kind, bits = struct.unpack_from(">II", blob, at)
    if (kind, bits) != (2, 32):
        raise ValueError("This disk image has checksums of an unknown kind.")
    if value is not None:
        struct.pack_into(">I", blob, at + 8, value)
    return struct.unpack_from(">I", blob, at + 8)[0]


def file_crc(path, size):
    crc = 0
    with open(path, "rb") as stream:
        while size:
            data = stream.read(min(size, 1 << 22))
            if not data:
                raise ValueError("This disk image is not complete.")
            crc = zlib.crc32(data, crc)
            size -= len(data)
    return crc


def entries(table):
    """(position in the table, kind, first byte, end, offset, length) of each block of a part."""
    for n in range(struct.unpack_from(">I", table, 200)[0]):
        kind, _, first, count, offset, length = struct.unpack_from(">IIQQQQ", table, 204 + 40 * n)
        if kind not in (0xFFFFFFFF, 0x7FFFFFFE):
            yield 204 + 40 * n, kind, first * SECTOR, (first + count) * SECTOR, offset, length


def part_crc(image, table):
    """The checksum of a part. Blocks marked as unused (kind 2) do not count."""
    crc = 0
    for _, kind, begin, end, _, _ in entries(table):
        if kind != 2:
            for at in range(begin, end, 1 << 22):
                crc = zlib.crc32(image[at:min(at + (1 << 22), end)], crc)
    return crc


def rewrite(path, out, found, tmp):
    """Write a copy of the image to `out` in which the scripts are replaced."""
    with path.open("rb") as stream:
        stream.seek(-512, 2)
        koly = bytearray(stream.read(512))
        if koly[:4] != b"koly":
            raise ValueError("This is not a Mac disk image that can be changed.")
        fork_at, fork_size = struct.unpack_from(">QQ", koly, 24)
        xml_at, xml_size = struct.unpack_from(">QQ", koly, 216)
        stream.seek(xml_at)
        tree = plistlib.loads(stream.read(xml_size))
    parts = tree["resource-fork"]["blkx"]
    tables = [bytearray(p["Data"]) for p in parts]
    if fork_at or xml_at < fork_size or zlib.crc32(b"".join(struct.pack(">I", crc_field(t, 64)) for t in tables)) != crc_field(koly, 352):
        raise ValueError("This disk image has an unknown layout.")
    raw = tmp / "parts"
    if unpack(path, raw, "-tdmg"):
        raise ValueError("Could not unpack this disk image. It may be damaged, or the drive may be full.")
    files = {int(p.name.split(".")[0]): p for p in raw.iterdir()}
    left = {data for _, _, data in found}
    found_data = sorted(left, key=len, reverse=True)
    size, places = fork_size, 0
    with out.open("w+b") as new:
        with path.open("rb") as stream:
            todo = fork_size
            while todo:
                data = stream.read(min(todo, 1 << 22))
                if not data:
                    raise ValueError("This disk image is not complete.")
                new.write(data)
                todo -= len(data)
        for index, table in enumerate(tables):
            part = files.get(index)
            if part is None:
                raise ValueError("This disk image has an unknown layout.")
            with part.open("r+b") as stream, mmap.mmap(stream.fileno(), 0) as image:
                if part_crc(image, table) != crc_field(table, 64):
                    raise ValueError("This disk image is damaged, or has an unknown layout.")
                touched = set()
                for data in found_data:
                    at = image.find(data)
                    while at >= 0:
                        image[at:at + len(data)] = note(len(data))
                        touched.add((at, at + len(data)))
                        left.discard(data)
                        at = image.find(data, at + len(data))
                places += len(touched)
                if not touched:
                    continue
                base, = struct.unpack_from(">Q", table, 24)
                for entry, _, begin, end, offset, length in entries(table):
                    if not any(a < end and b > begin for a, b in touched):
                        continue
                    new.seek(base + offset)           # the old text must not stay in the file either
                    new.write(bytes(length))
                    new.seek(size)
                    new.write(image[begin:end])       # stored without compression
                    struct.pack_into(">IIQQQQ", table, entry, 1, 0, begin // SECTOR, (end - begin) // SECTOR, size - base, end - begin)
                    size += end - begin
                crc_field(table, 64, part_crc(image, table))
        if left:
            raise ValueError("Could not find the script in this disk image.")
        if places != len(found):  # the same text somewhere else could belong to a game file
            raise ValueError("The script's text is in more places than expected. The disk image was not changed.")
        for part, table in zip(parts, tables):
            part["Data"] = bytes(table)
        new.flush()
        xml = plistlib.dumps(tree, sort_keys=False)
        struct.pack_into(">Q", koly, 32, size)
        struct.pack_into(">QQ", koly, 216, size, len(xml))
        crc_field(koly, 80, file_crc(out, size))
        crc_field(koly, 352, zlib.crc32(b"".join(struct.pack(">I", crc_field(t, 64)) for t in tables)))
        new.seek(size)
        new.write(xml + koly)


def compare(path, out, found, tmp):
    """Raise unless the two images hold the same bytes everywhere except in the text of the scripts."""
    before, after = tmp / "before", tmp / "after"
    for image, dest in ((path, before), (out, after)):
        if unpack(image, dest, "-tdmg"):
            raise ValueError("The safe copy could not be read. The disk image was not changed.")
    old, new = ({p.name: p for p in d.iterdir()} for d in (before, after))
    allowed = {data for _, _, data in found}
    same = old.keys() == new.keys()
    for name in old if same else ():
        with old[name].open("r+b") as a, new[name].open("r+b") as b, mmap.mmap(a.fileno(), 0) as x:
            if old[name].stat().st_size != new[name].stat().st_size:
                same = False
                break
            for data in allowed:
                at = x.find(data)
                while at >= 0:
                    b.seek(at)
                    same = same and b.read(len(data)) == note(len(data))
                    b.seek(at)
                    b.write(data)  # undo it in this temporary file, so that all the rest can be compared
                    at = x.find(data, at + len(data))
        same = same and filecmp.cmp(old[name], new[name], shallow=False)
    if not same:
        raise ValueError("The safe copy differs in more than the script. The disk image was not changed.")


def game_hashes(image, folder):
    """Check the app separately in case a script's bytes also occur inside game data."""
    if unpack(image, folder, "-ir!*.app/Contents/*"):
        raise ValueError("Could not verify every game file. The disk image was not changed.")
    hashes = {}
    for file in folder.rglob("*"):
        if file.is_symlink():
            raise ValueError("Cannot verify a linked game file. The disk image was not changed.")
        if file.is_file():
            with file.open("rb") as stream:
                hashes[file.relative_to(folder)] = hashlib.file_digest(stream, "sha256").digest()
    if not hashes:
        raise ValueError("No game files found. The disk image was not changed.")
    return hashes


def make_safe(path):
    """Replace the image by a safe copy of itself. The original stays as it was unless the copy passes every check."""
    path = Path(path).resolve()
    found = scan(path)
    if not found:
        return False
    with tempfile.TemporaryDirectory(dir=path.parent, prefix="making-safe-") as tmp:
        tmp = Path(tmp)
        out = tmp / path.name
        rewrite(path, out, found, tmp)
        if subprocess.call([sevenzip(), "t", str(out)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL):
            raise ValueError("The safe copy did not pass its test. The disk image was not changed.")
        shutil.rmtree(tmp / "parts")
        compare(path, out, found, tmp)
        original = game_hashes(path, tmp / "original-app")
        if original != game_hashes(out, tmp / "clean-app"):
            raise ValueError("Game files differ. The disk image was not changed.")
        print(f"Verified identical paths and SHA-256 hashes for all {len(original)} game files.", flush=True)
        if scan(out):
            raise ValueError("The safe copy still contains the script. The disk image was not changed.")
        os.replace(out, path)
    return True


def ask(exc):
    """Ask the person at this PC whether the image may be changed. Nobody to ask counts as no."""
    text = (f"{exc}\n\nOnly the text of the script is replaced. The game's files are compared afterwards and stay exactly the same. "
            "If anything else would change, the disk image is left as it is.\n\nMake this disk image safe now?")
    if os.name == "nt":  # a window, because the launcher has no input, and Python takes its empty input for a console
        import ctypes
        # Yes and No, warning sign, No is the default, in front of other windows
        return ctypes.windll.user32.MessageBoxW(None, text, "ChuChu Rocket! Universe Re-United", 0x4 | 0x30 | 0x100 | 0x10000) == 6
    if sys.stdin is not None and sys.stdin.isatty():
        return input(text + " [y/N] ").strip().lower() in ("y", "yes")
    return False


def confirm(path):
    """Go on at once with a safe image. Otherwise ask, and raise UnsafeImage if the answer is no."""
    try:
        check(path)
    except UnsafeImage as exc:
        if not ask(exc):
            raise
        print("Making the disk image safe. This takes less than a minute.", flush=True)
        make_safe(path)
        print("The disk image is safe now. Only the script was replaced.", flush=True)


def main():
    parser = argparse.ArgumentParser(description="Check a Mac disk image for harmful scripts, and offer to make it safe.")
    parser.add_argument("image", type=Path)
    parser.add_argument("--check", action="store_true", help="Only check. Never offer to change the image")
    args = parser.parse_args()
    try:
        (check if args.check else confirm)(args.image)
    except (ValueError, OSError) as exc:
        print(exc, file=sys.stderr)
        return 2
    print("No harmful script in this disk image.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
