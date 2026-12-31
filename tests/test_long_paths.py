"""Check that setup works in a deep folder on a PC with Windows' default limit of 259 characters. Needs Windows and 7-Zip. A built game is optional."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import source

LEVEL = "StreamingAssets/AssetBundles/osx/level_definitions/lavelle21_plane_12x9_remasteredclassic_stage23_thetour-2825547056"
BUNDLE = ROOT / "work/game/ChuChu Rocket Universe_Data" / LEVEL  # converted as well, if the game has been built here


def limited_python(folder):
    """Python as it runs on most PCs. It declares support for long paths, which lifts the limit where Windows is set to allow that."""
    base = Path(sys.base_prefix)
    folder.mkdir()
    for path in (base / "python.exe", *base.glob("python3*.dll"), *base.glob("vcruntime*.dll")):
        shutil.copy(path, folder)
    exe = folder / "python.exe"
    data = exe.read_bytes()
    start, tag = data.index(b"<longPathAware"), b"</longPathAware>"
    end = data.index(tag, start) + len(tag)
    exe.write_bytes(data[:start] + b" " * (end - start) + data[end:])
    return exe


def check(folder):
    """Runs in the limited Python, with a folder of 150 characters as the current one."""
    app = "Extra Folder/Chu Chu Rocket Universe.app/Contents/"
    with zipfile.ZipFile("game.dmg", "w") as z:  # 7-Zip goes by the contents, not the name
        z.writestr(app + "Info.plist", "x")
        z.writestr(app + "Resources/Data/" + LEVEL, "level")
        z.writestr(app + "Resources/Data/il2cpp_data/Metadata/global-metadata.dat", "metadata")
    for old in (False, True):
        path = source.disk_image(Path("game.dmg"))
        cache = path.parent
        assert path.name == "Chu Chu Rocket Universe.app" and cache.parent == folder / "work/sources", path
        assert [p.name for p in cache.parent.iterdir()] == [cache.name], "Temporary files left behind"
        level = path / "Contents/Resources/Data" / LEVEL
        assert len(str(level)) > 259
        try:
            level.read_bytes()
        except FileNotFoundError:
            pass
        else:
            raise AssertionError("This Python has no limit, so the test proves nothing")
        assert Path(source.long_path(level)).read_bytes() == b"level"
        with source.bundle(path) as (read, mac):
            assert mac and read("Contents/Resources/Data/" + LEVEL, 99) == b"level"
        assert source.shorten(path) == path
        # Images unpacked by releases before 2026.12.30.3 still have the extra folder.
        (cache / "Extra Folder").mkdir(exist_ok=True)
        long = path.rename(cache / "Extra Folder" / path.name)
        if old:
            assert source.shorten(long) == path and path.is_dir()

    out = folder / "work/game/ChuChu Rocket Universe_Data"
    assert len(str(out / LEVEL)) > 259
    convert = [sys.executable, ROOT / "tools/convert_assets.py", path / "Contents/Resources/Data", out]
    subprocess.run(convert, check=True)
    assert Path(source.long_path(out / LEVEL)).read_bytes() == b"level"
    if BUNDLE.is_file():
        shutil.copyfile(BUNDLE, source.long_path(level))
        text = subprocess.run(convert, stdout=subprocess.PIPE, text=True).stdout
        assert "converted 1 files, 0 failed" in text, text
        assert Path(source.long_path(out / LEVEL)).stat().st_size > 1000
    else:
        print("No built game here, so no Unity file was converted.")

    # An image that cannot be unpacked gets a message, also when it leaves deep files to clean up.
    with zipfile.ZipFile("bad.dmg", "w") as z:
        z.writestr(app + "Resources/Data/" + LEVEL, "level")
        z.writestr(app + "Info.plist", "damaged here")
    bad = Path("bad.dmg").read_bytes()
    Path("bad.dmg").write_bytes(bad.replace(b"damaged here", b"DAMAGED HERE"))
    try:
        source.disk_image(Path("bad.dmg"))
    except ValueError as exc:
        assert "Could not unpack this disk image" in str(exc), exc
    else:
        raise AssertionError("A damaged image was accepted")
    assert [p.name for p in cache.parent.iterdir()] == [cache.name], "Temporary files left behind"

    assert source.long_path(r"\\server\share\x") == r"\\?\UNC\server\share\x"
    assert source.long_path(source.long_path(folder)) == source.long_path(folder)


if __name__ == "__main__":
    if len(sys.argv) > 1:
        check(Path(sys.argv[1]))
        print("LONG PATHS TEST PASSED")
    else:
        tmp = tempfile.mkdtemp()
        try:
            root = Path(tmp).resolve()
            deep = root / ("deep folder " * 20)[:149 - len(str(root))].replace(" ", "_")
            deep.mkdir()
            exe = limited_python(root / "py")
            env = {**os.environ, "PYTHONHOME": sys.base_prefix, "PYTHONPATH": str(Path(sys.prefix, "Lib/site-packages"))}
            status = subprocess.call([exe, "-X", "utf8", Path(__file__).resolve(), deep], cwd=deep, env=env)
        finally:
            shutil.rmtree(source.long_path(tmp))
        sys.exit(status)
