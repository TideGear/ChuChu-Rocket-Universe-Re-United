"""Check that an unsafe disk image is never changed without a yes, and that cleaning it changes nothing but the script.

Usage: python tests/test_image_safety.py image.dmg    (a Mac 1.3.0 image with the "repair" script; works on a copy)
"""
import hashlib
from pathlib import Path
import shutil
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import image_safety
import source


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def refused(action, *args):
    try:
        action(*args)
    except ValueError as exc:
        return str(exc)
    raise AssertionError("An unsafe image was accepted")


def files(image, folder):
    image_safety.unpack(image, folder)
    return {p.relative_to(folder).as_posix(): digest(p) for p in folder.rglob("*") if not p.is_symlink() and p.is_file()}


def check(original, tmp):
    image = tmp / "game.dmg"
    shutil.copyfile(original, image)
    before = digest(image)
    scripts = {name for name, _, _ in image_safety.scan(image)}
    assert scripts, "This image has no harmful script, so the test proves nothing"
    asked = []
    image_safety.ask = lambda exc: asked.append(str(exc)) or False
    refused(image_safety.confirm, image)
    assert len(asked) == 1 and "make this disk image safe and still use it" in asked[0]
    assert "image_safety.py" in refused(source.disk_image, image)
    assert digest(image) == before, "Changed without a yes"

    # A copy that differs in more than the script must be thrown away.
    rewrite = image_safety.rewrite

    def careless(path, out, found, folder):
        rewrite(path, out, found, folder)
        image_safety.note = lambda size: b"x" * size
    note = image_safety.note
    image_safety.rewrite = careless
    assert "differs in more than the script" in refused(image_safety.make_safe, image)
    image_safety.rewrite, image_safety.note = rewrite, note
    assert digest(image) == before and [p.name for p in tmp.iterdir()] == ["game.dmg"]

    image_safety.ask = lambda exc: True
    image_safety.confirm(image)
    image_safety.ask = lambda exc: refused(lambda: None)  # a safe image must not lead to a question
    safe = digest(image)
    image_safety.confirm(image)
    assert digest(image) == safe != before
    old, new = files(original, tmp / "old"), files(image, tmp / "new")
    changed = {name for name in old.keys() | new.keys() if old.get(name) != new.get(name)}
    assert len(old) > 300 and {Path(name).name for name in changed} == scripts, changed
    print(f"IMAGE SAFETY TEST PASSED: {len(old)} files, only {len(changed)} script changed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder).resolve())
