"""Add the level files that only Mac 1.2.1 has to a converted 1.3.0 game.

    cut_import.py <Mac 1.2.1 AssetBundles/osx> <converted 1.3.0 AssetBundles/(osx|ios|android)> [folder for the originals and the player's own versions]

Both versions store levels the same way, so the board, the pieces, the arrows and any rules stay exactly as they are. The copy differs in:
- the platform mark, and the level's information record (title and mode), which 1.3.0 lacks and which is stored beside the level
- the world. 90 levels belong to an "Earth" that SEGA deleted from both versions, and 14 more name no world. They get the Moon's
- scenery that neither version has, which becomes the same piece of the level's own world, or is left out
- unfinished puzzles without any rules, which get the plain ones
- the 3 boss battles, which have no opponent. They get SEGA's boss of the same name, or its first one: portrait, texts and skill
- pieces that were never filled in, in 13 levels: mouse spawners without timing get one mouse every third of a second in any direction, and a spawner
  without instructions, springboards and trampolines without a path get the empty record that SEGA uses for "nothing happens"
The game crashes without any of these.
No existing file changes except the catalogue, which gains the levels and a "cut_levels" entry that the in-game list reads.
"""
import json
import hashlib
import re
import struct
import sys
from pathlib import Path

NAMES = (Path(__file__).parent / "mac_only.txt").read_text().split()
DOUBLE = "level57_challenge_plane_12x9_wip"      # one file with two different levels; the second becomes its own file
SECOND = DOUBLE + "_2"
LIST = "cut_levels"
NO_NAME_ID = -1225125244                         # no such text in the game's translations, so that it shows the title stored with the level
RULES = ("archive:/cab-18017a170cb98811f6ab69b86f097ef5/cab-18017a170cb98811f6ab69b86f097ef5", -3659270285448427492)  # "PuzzleLevelConditionsDefinition": bring the mice home
MOON = ("archive:/cab-14a20b1fbb992f788bb3728ea000fa03/cab-14a20b1fbb992f788bb3728ea000fa03", 6235469685017974152)   # "moon_asset_config"
BOSSES = {265900549: "c18_atkinson52_galaxy06_boss", None: "c09_atkinson61_galaxy03_boss"}    # BossName -> the level with that boss
ASSETS = {RULES: "game/definition_assets", MOON: "game/zone_moon_shared_assets"}


def plain(name):
    return re.sub(r"-[0-9]+$", "", name.lower())


def bundle_files(folder):
    return {plain(p.name): p for p in Path(folder).iterdir() if p.is_file()}


def load(path):
    import UnityPy
    env = UnityPy.load(Path(path).read_bytes())  # UnityPy cannot open a long path itself, and says nothing
    return env, next(f for f in env.file.files.values() if hasattr(f, "objects"))


def behaviours(sf):
    return {o.path_id: o for o in sf.objects.values() if o.type.name == "MonoBehaviour"}


class Information:
    """Every GameLevelInformation record of Mac 1.2.1 and what is needed to store one in another file."""

    def __init__(self, folder, game):
        _, self.sf = load(bundle_files(Path(folder) / "metagame")["metagamedata"])
        self.objects = {i: o for i, o in behaviours(self.sf).items() if "m_levelDefinitionName" in o.read_typetree()}
        self.trees = {i: o.read_typetree() for i, o in self.objects.items()}
        self.by_name = {}
        for tree in self.trees.values():
            self.by_name.setdefault(tree["m_levelDefinitionName"].lower(), tree)
        self.sample = next(iter(self.objects.values()))
        self.bosses = {}                         # BossName -> 1.3.0's level with that boss: file, its bundles, portrait and texts, skill
        for key, name in BOSSES.items():
            _, sf = load(bundle_files(Path(game) / "level_definitions")[name])
            level = next(t for t in (o.read_typetree() for o in behaviours(sf).values()) if "GameField" in t)
            listing = next(o for o in sf.objects.values() if o.type.name == "AssetBundle").read_typetree()
            bundles = [b for b in listing["m_Dependencies"] if not b.startswith("game/zone_")]
            self.bosses[key] = sf, bundles, level["BattleBossSetup"], level["AiConfiguration"]
        self.worlds = {}                         # inner file name -> world
        for name, path in bundle_files(Path(folder) / "game").items():
            found = re.fullmatch(r"zone_([a-z]+?)(_shared)?_assets", name)
            if found:
                inner = load(path)[1].name.lower()
                self.worlds["archive:/%s/%s" % (inner, inner)] = found[1]


def external(sf, source, file_id):
    """The number that `sf` uses for the file that `source` calls `file_id`; 0 is `source` itself."""
    return link(sf, source, source.externals[file_id - 1].path if file_id else "archive:/%s/%s" % ((source.name.lower(),) * 2))


def link(sf, source, path):
    import copy
    for i, item in enumerate(sf.externals, 1):
        if item.path.lower() == path.lower():
            return i
    item = copy.copy(next(x for x in source.externals if x.path.startswith("archive:/")))
    item.path = path
    sf.externals.append(item)
    return len(sf.externals)


def store(sf, source, sample, tree):
    """Put a record into `sf` and return its identifier. `sample` is one of the same type in `source`."""
    import copy
    kind = copy.copy(sample.serialized_type)
    if kind.script_type_index >= 0:
        script = copy.copy(source.script_types[kind.script_type_index])
        script.local_serialized_file_index = external(sf, source, script.local_serialized_file_index)
        kind.script_type_index = len(sf.script_types)
        sf.script_types.append(script)
    sf.types.append(kind)
    record = copy.copy(sample)
    record.assets_file, record.serialized_type, record.type_id = sf, kind, len(sf.types) - 1
    record.path_id = next(i for i in range(1, 1 << 20) if i not in sf.objects)
    sf.objects[record.path_id] = record
    record.save_typetree(moved(sf, source, tree))
    return record.path_id


def moved(sf, source, tree):
    """A copy of `tree` from `source` whose links work in `sf`."""
    if isinstance(tree, dict):
        if tree.keys() == {"m_FileID", "m_PathID"}:
            return {"m_FileID": external(sf, source, tree["m_FileID"]) if tree["m_PathID"] else 0, "m_PathID": tree["m_PathID"]}
        return {k: moved(sf, source, v) for k, v in tree.items()}
    return [moved(sf, source, v) for v in tree] if isinstance(tree, list) else tree


def scenery(wanted, world, shape, scenes):
    """The scene to use for `wanted` in this world, or None. The game only loads scenes of the level's own world and the common ones."""
    if scenes.get(wanted.lower(), ("", ""))[1] in (world, "common"):
        return scenes[wanted.lower()][0]
    kind = re.fullmatch(r"s_[a-z]+_(cap|scenics)_(.+)", wanted.lower())
    if kind:
        piece = kind[2].removesuffix("_old")
        plain_piece = re.sub(r"_[a-z]$", "", piece)
        tries = ["s_%s_%s_%s" % (world, kind[1], x) for x in (piece, plain_piece, plain_piece + "_a")]
    else:
        tries = ["s_skybox_%s%s" % (world, x) for x in ("_" + shape, "", "_sphere", "_plane")]
    return next((scenes[x][0] for x in tries if scenes.get(x, ("", ""))[1] == world), None)


def needs_cat_spawn(data):
    # Only multiplayerbattleleveldefinition. Its preplaced cat enters UpdateTurn without a trajectory.
    return hashlib.sha256(data).hexdigest() == "1f22120ee730eb5d002c3e98a52ebd8f16bedf78b327c1280bb7e6d6fabb606c"


def fill_pieces(data):
    """Give a value to what the level's pieces leave empty. They are stored in Odin Serializer's binary format."""
    def text(s):
        return b"\0" + struct.pack("<i", len(s)) + s.encode()

    def record(name, kind, body):                 # a named object with its type and a number, both new to this file
        nonlocal number
        number += 1
        return b"\x01" + text(name) + b"\x2f" + struct.pack("<i", number) + text(kind) + struct.pack("<i", number) + body() + b"\x05"

    number = 1000000
    if needs_cat_spawn(data):
        # The file already defines spawner, instruction array and instruction as Odin types 2, 3 and 4.
        # Reuse the cat's object ID, node, name and direction. Emit it once when play begins.
        cat = data.index(b"GameLogic.Definitions.EntityKapuKapuDef") - 11
        fields = data[data.index(b"\x17" + text("NodeId"), cat):-3]
        weights = record("ExitWeightings", "GameLogic.Definitions.EntitySpawnerBaseDef+SpawnerDirectionInstruction, Assembly-CSharp",
                         lambda: record("ExitDirectionWeightings", "System.Single[], mscorlib",
                                        lambda: b"\x08" + struct.pack("<ii4f", 4, 4, 1, 0, 0, 0)))
        data = (data[:cat] + b"\x02\x30" + struct.pack("<ii", 2, 5) + fields
                + b"\x01" + text("Instructions") + b"\x30" + struct.pack("<ii", 3, 6)
                + b"\x06" + struct.pack("<q", 1) + b"\x04\x30" + struct.pack("<i", 4)
                + b"\x1f" + text("StartTime") + struct.pack("<f", 0) + weights
                + b"\x1d" + text("UnitType") + struct.pack("<q", 1)
                + b"\x17" + text("Count") + struct.pack("<i", 1) + b"\x2d" + text("Interval")
                + b"\x2b" + text("Repeat") + b"\x00\x05\x07\x05"
                + b"\x17" + text("RandomSeed") + struct.pack("<i", 0) + b"\x05\x07\x05")
    path = lambda: record("m_path", "System.Int32[], mscorlib", lambda: b"\x08" + struct.pack("<ii", 0, 4)) + b"\x17" + text("m_turns") + struct.pack("<i", 2)
    values = {"Interval": ("System.Single[], mscorlib", lambda: b"\x08" + struct.pack("<iif", 1, 4, 1 / 3)),
              "ExitWeightings": ("GameLogic.Definitions.EntitySpawnerBaseDef+SpawnerDirectionInstruction, Assembly-CSharp", lambda: record(
                  "ExitDirectionWeightings", "System.Single[], mscorlib", lambda: b"\x08" + struct.pack("<ii4f", 4, 4, 1, 1, 1, 1))),
              "Instructions": ("GameLogic.Definitions.EntitySpawnerDef+SpawnerInstruction[], Assembly-CSharp", lambda: b"\x06" + bytes(8) + b"\x07")}
    for name in ("m_trajectory", "m_trajectoryRight", "m_trajectoryForward", "m_trajectoryLeft", "m_trajectoryBack"):
        values[name] = "GameLogic.Definitions.TrajectoryProjectileDef, Assembly-CSharp", path
    for name, (kind, body) in values.items():
        first, *rest = data.split(b"\x2d" + text(name))   # a named null
        data = first + b"".join(record(name, kind, body) + part for part in rest)
    return data


def convert(source, target, name, infos, platform, scenes):
    """Write one level. Returns its mode, title and container path, and what was repaired."""
    done = []
    from UnityPy.enums import BuildTarget
    env, sf = load(source)
    trees = {i: o.read_typetree() for i, o in behaviours(sf).items()}
    listing = next(o for o in sf.objects.values() if o.type.name == "AssetBundle")
    manifest = listing.read_typetree()
    levels = [e for e in manifest["m_Container"] if "GameField" in trees.get(e[1]["asset"]["m_PathID"], {})]
    path, entry = levels[1 if name == SECOND else 0]
    level_id = entry["asset"]["m_PathID"]
    level = trees[level_id]
    own = name if name != SECOND else DOUBLE
    linked = infos.trees.get(level["Information"]["m_PathID"])
    exact = infos.by_name.get(own) if own != DOUBLE else None
    if linked and linked["m_levelDefinitionName"].lower() == own:
        exact = linked
    tree = dict(exact or linked or next(iter(infos.trees.values())))
    title = exact["m_levelNameFallback"].strip() if exact else ""
    if not (exact or linked):
        tree["m_gameModeType"] = 0
    if name == SECOND:
        title = (title or name) + " WIP"
    tree.update(m_Name=name + "_levelinformation", m_levelDefinitionName=name, m_levelNameId=NO_NAME_ID, m_levelNameFallback=title or name)
    added = store(sf, infos.sf, infos.sample, tree)
    level["Information"] = {"m_FileID": 0, "m_PathID": added}
    needed = [{"m_FileID": 0, "m_PathID": added}]
    def use(key, what):
        level[key] = {"m_FileID": link(sf, infos.sf, what[0]), "m_PathID": what[1]}
        needed.append(level[key])
        others.append(ASSETS[what])

    others = ["metagame/metagamedata"]
    if not level["AssetConfiguration"]["m_PathID"]:
        use("AssetConfiguration", MOON)
        done.append("It had no world that still exists. It is on the Moon now.")
    world = infos.worlds[sf.externals[level["AssetConfiguration"]["m_FileID"] - 1].path.lower()]
    words = " ".join([s["SceneName"] for s in level["ExtraScenes"]] + [name])
    shape = (re.findall(r"plane|cube|sphere|cylinder", words) or ["plane"])[0]
    chosen = {}
    for scene in level["ExtraScenes"]:
        found = scenery(scene["SceneName"], world, shape, scenes)
        if (found or "").lower() != scene["SceneName"].lower():
            done.append("Scenery %s is not available here: %s." % (scene["SceneName"], "replaced with " + found if found else "left out"))
        if found:
            chosen.setdefault(found, {**scene, "SceneName": found})
    level["ExtraScenes"] = list(chosen.values())
    if not level["LevelConditions"]["m_PathID"] and tree["m_gameModeType"] == 0:
        use("LevelConditions", RULES)
        done.append("It had no rules. It has the plain puzzle rules now: bring the mice home.")
    if tree["m_gameModeType"] == 3 and not level["AiConfiguration"]["m_PathID"]:
        setup = level["BattleBossSetup"]
        source_file, bundles, boss, skill = infos.bosses.get(setup["BossName"], infos.bosses[None])
        keep = {k: setup[k] for k in ("ScoreDifference2Stars", "ScoreDifference3Stars", "LevelTimeSec") if setup[k]}
        level["BattleBossSetup"] = setup = {**moved(sf, source_file, boss), **keep}
        level["AiConfiguration"] = moved(sf, source_file, skill)
        needed += [level["AiConfiguration"]] + [v for v in setup.values() if isinstance(v, dict) and v["m_PathID"]]
        others += bundles
        done.append("It had no opponent. It has the skill, portrait and texts of one of the game's bosses now.")
    sf.objects[level_id].save_typetree(level)
    for i, part in trees.items():
        if "serializationData" in part:
            old = bytes(part["serializationData"]["SerializedBytes"])
            new = fill_pieces(old)
            if new != old:
                if needs_cat_spawn(old):
                    done.append("The cat spawns once at its original tile when play begins so it has a movement path.")
                done.append("Some pieces were not set up (mouse spawners, springboards or trampolines). They have plain values now.")
                part["serializationData"]["SerializedBytes"] = list(new)
                sf.objects[i].save_typetree(part)
    # Unity loads what an entry's preload range names, so the level's range is repeated at the end with the additions.
    for other in others:
        if other not in manifest["m_Dependencies"]:
            manifest["m_Dependencies"].append(other)
    table, first = manifest["m_PreloadTable"], entry["preloadIndex"]
    entry.update(preloadIndex=len(table), preloadSize=entry["preloadSize"] + len(needed))
    table += table[first:first + entry["preloadSize"] - len(needed)] + needed
    if name in (DOUBLE, SECOND):
        manifest["m_Container"] = [[path, entry]]
    if name == SECOND:
        manifest["m_Name"] = manifest["m_AssetBundleName"] = "level_definitions/" + name
        rename(env.file, sf, name)
    listing.save_typetree(manifest)
    sf._m_target_platform, sf.target_platform = platform, BuildTarget(platform)
    sf.mark_changed()
    Path(target).write_bytes(env.file.save(packer="lz4"))
    return tree["m_gameModeType"], tree["m_levelNameFallback"], path, done


def rename(bundle, sf, name):
    """Unity refuses two open bundles whose inner files have the same name."""
    import hashlib
    new = "CAB-" + hashlib.md5(name.encode()).hexdigest()
    bundle.files = {(new if f is sf else k): f for k, f in bundle.files.items()}
    sf.name = new


_infos = None


def job(args):
    global _infos
    folder, game, source, target, name, platform, scenes = args
    if _infos is None:
        _infos = Information(folder, game)
    return name, convert(source, target, name, _infos, platform, scenes)


def prepare_folder(folder, have):
    """The player's folder: SEGA's level files as they were, and a place for the player's own versions, which replace them."""
    import shutil
    for name in ("original", "custom"):
        (folder / name).mkdir(parents=True, exist_ok=True)
    for name in NAMES:
        if not (folder / "original" / name).exists():
            shutil.copyfile(have[name], folder / "original" / name)
    (folder / "Read me.txt").write_text("""CUT LEVELS

original    The level files of Mac version 1.2.1, exactly as SEGA left them. The game does not read this folder.
custom      Put your own version of a level here, under the same file name, and run CutLevels.cmd. The game then uses it in place
            of the original. Delete it and run CutLevels.cmd again to go back. Anything your version leaves empty is still repaired.
What was changed.txt    Every level that had to be repaired to run, and how.

The files are Unity asset bundles (Unity 2018.4). UABEA and UnityPy can open them.
""", encoding="utf8")
    return {plain(p.name): p for p in (folder / "custom").iterdir() if p.is_file() and plain(p.name) in NAMES}


def add_levels(mac, game, workers=None, folder=None):
    """Add the levels to `game`. Safe to repeat. Returns how many it now has. `folder`: see prepare_folder."""
    mac, game = Path(mac), Path(game)
    have = bundle_files(mac / "level_definitions")
    missing = [n for n in NAMES if n not in have]
    if missing:
        raise ValueError("This is not the tested Mac 1.2.1 copy: %d of its extra levels are missing." % len(missing))
    catalogue = game / "inapp_catalogue"
    data = json.loads(catalogue.read_text(encoding="utf8"))
    extra = {"level_definitions/" + n for n in [*NAMES, SECOND]} | {LIST}
    data["m_bundleInfo"] = infos = [b for b in data["m_bundleInfo"] if b["name"] not in extra]
    scenes = {a["name"].lower(): (a["name"], re.sub(r"^game/(zone_)?|_scenes$", "", b["name"]))
              for b in infos if b["name"].endswith("scenes") for a in b["assetList"]}
    known = {b["name"] for b in infos}
    _, sample = load(game / next(b["filename"] for b in infos if b["name"].startswith("level_definitions/")))
    entries = {b["name"]: b for b in json.loads((mac / "inapp_catalogue").read_text(encoding="utf8"))["m_bundleInfo"]}
    own = prepare_folder(Path(folder), have) if folder else {}
    todo = []
    for name in [*NAMES, SECOND]:
        key = DOUBLE if name == SECOND else name
        source = own.get(key, have[key])
        number = re.search(r"-[0-9]+$", have[key].name).group()
        todo.append((str(mac), str(game), str(source), str(game / "level_definitions" / (name + number)), name, sample._m_target_platform, scenes))
    if workers == 0:
        global _infos
        _infos = None
        try:
            done = dict(map(job, todo))
        finally:
            _infos = None
    else:
        from concurrent.futures import ProcessPoolExecutor
        with ProcessPoolExecutor(workers) as pool:
            done = dict(pool.map(job, todo, chunksize=8))
    listed = []  # the game looks levels up by name in every entry, so the list must not use the plain names
    for *_, target, name, _, _ in todo:
        mode, title, path, repairs = done[name]
        asset = {"name": name, "path": path, "isSub": 0, "isGO": 0}
        entry = entries["level_definitions/" + (DOUBLE if name == SECOND else name)]
        infos.append({**entry, "name": "level_definitions/" + name, "filename": "level_definitions/" + Path(target).name,
                      "dependencies": [d for d in entry["dependencies"] if d in known], "assetList": [asset]})
        listed.append({"name": "cut|" + name, "path": "%d%s|%s" % (mode, "r" if repairs else "-", title), "isSub": 0, "isGO": 0})
    infos.append({**entry, "name": LIST, "filename": LIST, "dependencies": [], "assetList": listed})
    temporary = catalogue.with_name("inapp_catalogue.tmp")
    temporary.write_text(json.dumps(data, separators=(",", ":"), ensure_ascii=False), encoding="utf8")
    temporary.replace(catalogue)
    if folder:
        lines = ["Every level also has its title and the kind of game stored with it, because version 1.3.0 does not know them.", ""]
        for name in [*NAMES, SECOND]:
            if done[name][3]:
                lines += ["%s (%s)%s" % (done[name][1], name, ", your own version" if name in own else ""), *("    " + x for x in done[name][3]), ""]
        (Path(folder) / "What was changed.txt").write_text("\n".join(lines), encoding="utf8")
    return len(todo)


def unpack_mac_zip(archive, dest):
    """Read only the bundles needed by the on-device importer, into a fresh directory."""
    import plistlib
    import zipfile
    import shutil
    with zipfile.ZipFile(archive) as z:
        apps = [n for n in z.namelist() if n.endswith(".app/Contents/Info.plist") and not n.startswith("__MACOSX/")]
        if (len(apps) != 1 or z.getinfo(apps[0]).file_size > 1048576 or
                plistlib.loads(z.read(apps[0])).get("CFBundleShortVersionString") != "1.2.1"):
            raise ValueError("Select a ZIP containing one Mac 1.2.1 .app for Cut Levels.")
        prefix = apps[0][:-len("Info.plist")] + "Resources/Data/StreamingAssets/AssetBundles/osx/"
        remaining = 512 << 20
        for item in z.infolist():
            if not item.filename.startswith(prefix):
                continue
            rel = item.filename[len(prefix):]
            if rel != "inapp_catalogue":
                if not re.fullmatch(r"(level_definitions|metagame|game)/[a-zA-Z0-9_.-]+", rel):
                    continue
                name = plain(rel.split("/")[1])
                if name not in NAMES and name != "metagamedata" and not re.fullmatch("zone_.*_assets", name):
                    continue
            remaining -= item.file_size
            if remaining < 0:
                raise ValueError("Mac level files exceed the expected size.")
            target = Path(dest) / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            with z.open(item) as src, target.open("xb") as out:
                shutil.copyfileobj(src, out)
    return Path(dest)


def find_mac_levels(source, explicit=None, cache=None):
    """Resolve an optional companion copy without ever modifying it without consent."""
    from source import inspect_source, mac_copies
    import image_safety
    path = explicit
    if not path:
        folders = dict.fromkeys([Path(source).resolve().parent, Path.cwd(), Path.cwd() / "Original Game Files"])
        path = next((p for version, p in mac_copies(*folders) if version == "1.2.1"), None)
    if not path and cache and cache.is_file():
        saved = Path(cache.read_text(encoding="utf8").strip())
        if (saved / "inapp_catalogue").is_file():
            return saved
    if not path:
        print("For Cut Levels, put the Mac 1.2.1 .dmg or .app beside your 1.3.0 copy and run setup again. Normal play needs only 1.3.0.")
        return None
    path = Path(path)
    if path.suffix.lower() == ".dmg":
        image_safety.confirm(path)
    app, report, _ = inspect_source(path)
    if report["version"] != "1.2.1" or report["windows"] != "supported":
        raise ValueError("Cut Levels requires the supported Mac 1.2.1 copy.")
    return app / "Contents/Resources/Data/StreamingAssets/AssetBundles/osx"


def windows_import(source, target):
    cache = Path("work/cut-source.txt")
    mac = find_mac_levels(source, cache=cache)
    if mac:
        count = add_levels(mac, target, workers=4, folder="Cut Levels")
        cache.write_text(str(mac.resolve()), encoding="utf8")
        print(f"Cut Levels added {count} entries from {len(NAMES)} files.")


if __name__ == "__main__" and sys.argv[1] == "--windows":
    windows_import(sys.argv[2], sys.argv[3])
elif __name__ == "__main__":
    print(add_levels(sys.argv[1], sys.argv[2], folder=sys.argv[3] if len(sys.argv) > 3 else None), "cut levels added")
