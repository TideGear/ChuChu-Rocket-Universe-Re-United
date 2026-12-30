"""Check that setup can supply Git Bash and 7-Zip itself. Needs Windows and the internet, no game files.

Usage: python tests/test_build_tools.py [folder]    (the tools go in folder/work/tools)
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import launcher

NEEDED = "cygpath sha256sum curl sed grep tail tr sort cmp"


def check(root):
    os.environ["CCR_PORTABLE_TOOLS"] = "1"
    bash, sevenzip = launcher.build_tools(root)
    for tool in (bash, sevenzip):
        assert tool.is_relative_to(root / "work/tools"), tool
    # Only Windows' own programs on PATH, as on a PC without Git.
    env = {**os.environ, "PATH": str(Path(os.environ["SystemRoot"], "System32"))}
    subprocess.run([bash, "-c", f"for x in {NEEDED}; do command -v $x || exit 1; done; curl -sSIf https://github.com >/dev/null"],
                   env=env, check=True)
    subprocess.run([sevenzip, "i"], stdout=subprocess.DEVNULL, check=True)
    assert launcher.build_tools(root) == (bash, sevenzip)
    try:
        launcher.fetch("7zr.exe", "", "0" * 64, root / "work/tools")
    except ValueError as exc:
        assert "damaged" in str(exc)
    else:
        raise AssertionError("A wrong checksum was accepted")
    print("BUILD TOOLS TEST PASSED")


if __name__ == "__main__":
    if len(sys.argv) > 1:
        check(Path(sys.argv[1]).resolve())
    else:
        with tempfile.TemporaryDirectory() as tmp:
            check(Path(tmp).resolve())
