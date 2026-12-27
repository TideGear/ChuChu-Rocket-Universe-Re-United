"""Exercise the Android tile reader on the host using locally exported boards."""
import ctypes as c
from pathlib import Path
import struct
import subprocess
import zipfile

root = Path(__file__).resolve().parents[1]
work = root / "work"
dll = work / "t/board.dll"
dll.parent.mkdir(exist_ok=True)
compiler = next((work / "llvm").glob("*/bin/clang++.exe"))
subprocess.run([compiler, "-shared", "-O2", "-static", root / "src/board.cpp", "-o", dll], check=True)
lib = c.CDLL(str(dll))
tile = lib.ccr_tile
tile.argtypes = [c.c_void_p, c.c_size_t, c.c_uint32, c.c_void_p]
tile.restype = c.c_bool
out = c.create_string_buffer(68)
sample = struct.pack("<4sI9f8i", b"CCR1", 1, *([0.] * 9), -1, -1, 0, 0, 0, -1, 0, 0)
assert tile(sample, len(sample), 0, out)
assert not tile(sample, len(sample)-1, 0, out)
assert not tile(sample, len(sample), 1, out)
assert not tile(sample[:44]+struct.pack("<i", 1)+sample[48:], len(sample), 0, out)
assert not tile(sample[:8]+struct.pack("<f", float("nan"))+sample[12:], len(sample), 0, out)
for path in (work / "android").glob("*/boards.zip"):
    total = 0
    with zipfile.ZipFile(path) as z:
        for name in z.namelist():
            data = z.read(name)
            count = struct.unpack_from("<I", data, 4)[0]
            for i in range(count):
                assert tile(data, len(data), i, out), (name, i)
                assert out.raw == data[8+i*68:8+(i+1)*68]
            total += count
        print(path.parent.name, len(z.namelist()), "graphs,", total, "tiles passed")
