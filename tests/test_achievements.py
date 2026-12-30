"""Check every achievement id the game can report against the catalog in src/achievement_catalog.h.

The ids come from the constellation maps in the player's own metagame bundle. An id missing from the
catalog would never unlock.
"""
import pathlib, re, struct
import UnityPy

ROOT = pathlib.Path(__file__).resolve().parents[1]
names = {int(v): k for k, v in re.findall(r"const Strings (ACHIEVEMENT_\w+) = (-?\d+);",
                                          (ROOT / "work/dump/dump.cs").read_text("utf-8", "replace"))}
rows = re.findall(r'\{"(\w+)", "([^"]+)", (-?\d+), (-?\d+),', (ROOT / "src/achievement_catalog.h").read_text("utf-8"))
bundle, = (ROOT / "work/game/ChuChu Rocket Universe_Data/StreamingAssets/AssetBundles/osx/metagame").glob("metagamedata-*")

reported = set()
for obj in UnityPy.load(str(bundle)).objects:
    if obj.type.name != "MonoBehaviour":
        continue
    raw = obj.get_raw_data()
    for i in range(32, len(raw) - 7, 4):
        value, size = struct.unpack_from("<ii", raw, i)
        if value in names:  # a map node's id is followed by an optional prefix, such as "arcadeFTUX."
            prefix = raw[i + 8:i + 8 + size] if 0 < size < 40 else b""
            reported.add("grp." + (prefix.decode() if re.fullmatch(rb"[\w.]+", prefix) else "") + names[value])

catalog = {raw_id for _, raw_id, _, _ in rows}
assert len(rows) == len(catalog) == 37, len(rows)
assert reported == catalog, reported ^ catalog
for key, raw_id, title, desc in rows:
    assert raw_id.endswith(key), raw_id
    assert names[int(title)] == "ACHIEVEMENT_TITLE_" + key and names[int(desc)] == "ACHIEVEMENT_DESC_" + key, key
# Every constellation has a medal symbol, and the game has that picture.
symbols = dict(re.findall(r'\{"(\w+)", "(constellation_\w+)"\}', (ROOT / "src/achievement_catalog.h").read_text("utf-8")))
assert {key.split("_", 2)[2] for key, *_ in rows if key.startswith("CONSTELLATION")} == set(symbols) and len(symbols) == 18
sprites, = (ROOT / "work/game/ChuChu Rocket Universe_Data/StreamingAssets/AssetBundles/osx/common").glob("sprites-*")
have = {path.rsplit("/", 1)[-1] for path in UnityPy.load(str(sprites)).container}
assert not {s + ".png" for s in symbols.values()} - have, {s + ".png" for s in symbols.values()} - have

print(len(rows), "achievement ids match the game's maps")
