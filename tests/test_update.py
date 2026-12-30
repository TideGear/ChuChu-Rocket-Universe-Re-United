"""Check that an update builds the game again and that setup downloads its tools only once. Needs Windows, no game files."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

SOURCE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SOURCE / "tools"))
import launcher

GAME = "work/game/ChuChu Rocket Universe.exe"
# Stands in for setup.sh. "fail" says where it stops.
SETUP = r"""set -e; echo run >> work/runs.txt; mkdir -p work/game; cygpath -m "$1/Contents" > work/source.txt
[ "$(cat fail 2>/dev/null)" != early ] || exit 1
echo x > work/unfinished.txt; cp src/code.txt work/game/GameAssembly.dll
[ "$(cat fail 2>/dev/null)" != late ] || exit 1
echo x > work/game/CcrRuntime.dll; echo x > "work/game/ChuChu Rocket Universe.exe"; rm work/unfinished.txt
"""


def check_rebuild(root, data=None):
    install = root / "install"
    (install / "src").mkdir(parents=True)
    (install / "setup.sh").write_bytes(SETUP.encode())
    code = install / "src/code.txt"
    code.write_text("1")
    app = root / "My Gämé.app"
    (app / "Contents").mkdir(parents=True)
    port = data / "port" if data else install
    launcher.ROOT, launcher.BUILD_FILES = install, ["setup.sh", "src/code.txt"]
    launcher.pick_image = lambda: picked
    picked, played = app, []
    real = subprocess.call

    def call(command, **kw):
        if Path(command[0]) == port / GAME:
            played.append([str(c) for c in command[1:]])
            return 0
        return real(command, **kw)

    def start(*args):
        """Return (exit code, builds, game starts)."""
        sys.argv = ["launcher.py", *map(str, args)]
        runs = port / "work/runs.txt"
        before, played[:] = runs.read_text().count("run") if runs.exists() else 0, []
        try:
            status = launcher.main()
        except ValueError as exc:
            print(exc)
            status = 1
        except SystemExit as exc:
            print(exc)
            status = exc.code
        return status, (runs.read_text().count("run") if runs.exists() else 0) - before, len(played)

    launcher.subprocess.call = call
    try:
        if data:
            assert start() == (1, 0, 0), "A launcher has to run its own setup step first"
            assert start("--prepare", app) == (0, 1, 0)
            assert start() == (0, 0, 1)
        else:
            assert start() == (0, 1, 1)
        assert start("-foo", "1", "--windowed") == (0, 0, 1) and played[0][-2:] == ["-foo", "1"] and "-screen-width" in played[0]

        stale = port / "build/old.o"
        stale.parent.mkdir(exist_ok=True)
        stale.write_text("")
        code.write_text("2")
        assert start() == (0, 1, 1) and (port / "work/game/GameAssembly.dll").read_text() == "2" and not stale.exists()
        assert start() == (0, 0, 1)

        # Back to an older release that knows nothing of the record, then forward again.
        (port / "work/game/GameAssembly.dll").write_text("1")
        assert start() == (0, 1, 1)
        # An install from before there was a record.
        (port / "work/built.txt").unlink()
        assert start() == (0, 1, 1)

        # A build that fails before it touches the game leaves the old one to play. Later, there is none.
        code.write_text("3")
        (install / "fail").write_text("early")
        if data:
            shutil.copy(install / "fail", port)
        assert start() == (0, 1, 1) and start() == (0, 1, 1)
        (port / "fail").write_text("late")
        assert start() == (1, 1, 0) and start() == (1, 1, 0)
        (port / "fail").unlink()
        assert start() == (0, 1, 1) and start() == (0, 0, 1)

        # The game's files are gone from where they were: ask, or play the old one if there is no answer.
        code.write_text("4")
        app.rename(root / "moved.app")
        picked = None
        assert start() == (0, 0, 1)
        picked = root / "moved.app"
        assert start() == ((0, 0, 1) if data else (0, 1, 1))
        assert start("--prepare", picked)[0] == 0 and start() == (0, 0, 1)

        # Not while another one is building, and not while the game runs.
        code.write_text("5")
        with launcher.only_builder(port):
            assert start() == ("The game is already being built. Wait for it to finish.", 0, 0)
        dll = port / "work/game/GameAssembly.dll"
        shutil.copy(Path(os.environ["SystemRoot"], "System32/version.dll"), dll)
        import ctypes
        loaded = ctypes.WinDLL(str(dll))
        try:
            status, builds, starts = start()
            assert status.startswith("Close the game first.") and (builds, starts) == (0, 0)
        finally:
            ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(loaded._handle))
        assert start() == (0, 1, 1)
        (install / ".git").mkdir()
        code.write_text("6")
        assert start() == (0, 0, 1), "A source checkout is built by hand"
    finally:
        launcher.subprocess.call = real


def check_tools(root, bash, sevenzip):
    text = (SOURCE / "setup.sh").read_text(encoding="utf-8")
    function = re.search(r'^unpacked\(\) \{.*?rm -f "\$file"; \}$', text, re.M | re.S)[0]
    sums = {}
    for version in "12":
        with zipfile.ZipFile(root / f"server{version}.zip", "w") as z:
            z.writestr("tool.txt", version)
        sums[version] = hashlib.sha256((root / f"server{version}.zip").read_bytes()).hexdigest()
    (root / "work/dl").mkdir(parents=True)
    tool, archive, stamp = root / "work/tool/tool.txt", root / "work/dl/tool.zip", root / "work/tool.sha256"

    def run(version="1", url=None, sum=None):
        url = url or (root / f"server{version}.zip").as_uri()
        script = f'set -euo pipefail; Z="$SEVENZIP"\n{function}\nunpacked work/tool tool.zip "{url}" {sum or sums[version]} & wait $!'
        r = subprocess.run([bash, "-c", script], cwd=root, env={**os.environ, "SEVENZIP": Path(sevenzip).as_posix()},
                           stderr=subprocess.PIPE, text=True, encoding="utf-8")
        return r.returncode, r.stderr

    gone = "file:///C:/no/such/file"
    status, error = run(url=gone)
    assert status and "Could not download tool.zip" in error and not tool.exists()
    status, error = run(sum="0" * 64)
    assert status and "was damaged" in error and not archive.exists() and not tool.exists()
    assert run() == (0, "") and tool.read_text() == "1" and not archive.exists() and stamp.read_text().strip() == sums["1"]
    assert run(url=gone) == (0, ""), "Downloaded again"
    assert run("2", url=gone)[0] and tool.read_text() == "1", "A failed update removed the old tool"
    assert run("2") == (0, "") and tool.read_text() == "2"

    # From an older release: no stamp, and the archive is still there. Trust the folder only if the game was finished.
    stamp.unlink()
    tool.write_text("half")
    shutil.copy(root / "server2.zip", archive)
    assert run("2", url=gone) == (0, "") and tool.read_text() == "2" and not archive.exists()
    stamp.unlink()
    tool.write_text("whole")
    shutil.copy(root / "server2.zip", archive)
    (root / GAME).parent.mkdir(parents=True)
    (root / GAME).write_text("")
    assert run("2", url=gone) == (0, "") and tool.read_text() == "whole" and not archive.exists() and stamp.exists()

    # An archive with the right checksum that cannot be unpacked, as on a full drive.
    bad = root / "server3.zip"
    bad.write_text("not an archive")
    status, error = run("3", sum=hashlib.sha256(bad.read_bytes()).hexdigest())
    assert status and "Could not unpack tool.zip" in error and tool.read_text() == "whole"


if __name__ == "__main__":
    os.environ.pop("RECOMPLAUNCHER_DATA", None)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp).resolve()
        (tmp / "tools here").mkdir()
        check_tools(tmp / "tools here", *launcher.build_tools(tmp))
        check_rebuild(tmp / "Jörg's ZIP")
        os.environ["RECOMPLAUNCHER_DATA"] = str(tmp / "data")
        check_rebuild(tmp / "managed", tmp / "data")
    print("UPDATE TEST PASSED")
