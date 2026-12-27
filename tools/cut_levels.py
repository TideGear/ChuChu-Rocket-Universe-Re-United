"""Build a separate, local preview of the selected unused Mac level."""
import argparse
import asyncio
from collections import Counter, defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import UnityPy
from board_preview import write_preview

from lan_server import DATA, ROOT, Server
from multiplayer import host_game, launch, local_ip

GAME = ROOT / "work/game"
DATA_DIR = DATA.parents[2].name
BUNDLES = Path(DATA_DIR) / "StreamingAssets/AssetBundles/osx"
PREVIEW = ROOT / "work/cut"
NAMES = (Path(__file__).parent / "mac_only.txt").read_text().splitlines()
MODES = ("Puzzle", "Challenge", "Battle", "Boss Battle")
INDEX = ROOT / "work/level-audit.json"
DROP = "multiplayer07_plane_12x12_the_drop"
DOUBLE = "level57_challenge_plane_12x9_wip"
ALT = DOUBLE + ".2"


def scene_names():
    scenes = set()
    for path in (GAME / BUNDLES / "game").glob("*scenes-*"):
        for obj in UnityPy.load(str(path)).objects:
            if obj.type.name == "AssetBundle":
                scenes.update(Path(k).stem.lower() for k, _ in obj.read_typetree()["m_Container"])
    if not scenes:
        raise ValueError("No scene bundles found. Run setup first.")
    return scenes


def bundles():
    return {re.sub(r"-[0-9]+$", "", p.name.lower()): p for p in
            (GAME / BUNDLES / "level_definitions").iterdir() if p.is_file()}


def metadata():
    path = next((GAME / BUNDLES / "metagame").glob("metagamedata-*"))
    env = UnityPy.load(str(path))
    objs = {obj.path_id: obj for obj in env.objects}

    def ref(link):
        return objs[link["m_PathID"]]

    root = next(o.read_typetree() for o in env.objects if o.type.name == "MonoBehaviour"
                and o.peek_name() == "MetagameData")
    graphs = [ref(g) for zone in root["m_zones"] for g in ref(zone).read_typetree()["m_graphs"]]
    return path, env, objs, graphs


def level_data(env):
    return {o.path_id: o.read_typetree() for o in env.objects if o.type.name == "MonoBehaviour"}


def part(data, key):
    return next(d for d in data.values() if key in d)


def fingerprint(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def audit():
    paths = bundles()
    scenes = scene_names()
    _, _, objs, graphs = metadata()
    story = {objs[n["m_levelToPlay"]["m_PathID"]].read_typetree()["m_levelDefinitionName"].lower()
             for graph in graphs for n in graph.read_typetree()["m_nodes"] if n["m_levelToPlay"]["m_PathID"]}
    battle = {name for pack in Server(DATA.read_bytes()).packs.values() for name in pack}
    rows = {}
    for name, path in [*sorted(paths.items()), (ALT, paths[DOUBLE])]:
        data = level_data(UnityPy.load(str(path)))
        level = [t for t in data.values() if "GameField" in t][int(name == ALT)]
        info = objs.get(level["Information"]["m_PathID"])
        info = info.read_typetree() if info else {}
        field = data[level["GameField"]["m_PathID"]]
        board = [field[k] for k in ("GameFieldNodes", "GameFieldFences", "GameFieldBridges")]
        entities = data[level["GameEntities"]["m_PathID"]]["serializationData"]
        inventory = {k: v for k, v in level["Setup"].items() if k.endswith("ArrowCount")}
        mode = info.get("m_gameModeType")
        layout = fingerprint(board)
        objects = fingerprint(entities)
        rules = fingerprint([inventory, level["LevelConditions"], mode, level["BattleBossSetup"]])
        rows[name] = dict(mode=MODES[mode] if mode in range(4) else "Unknown",
                          title=info.get("m_levelNameFallback", ""), ref=info.get("m_levelDefinitionName", "").lower(),
                          missing=[s["SceneName"] for s in level["ExtraScenes"]
                                   if s["SceneName"].lower() not in scenes],
                          selectable=name in story | battle, layout=layout, entities=objects, rules=rules)
    for n in [*NAMES, ALT]:
        rows[n]["match"] = [other for other in sorted(paths.keys() - set(NAMES))
                            if all(rows[n][k] == rows[other][k] for k in ("layout", "entities", "rules"))]
    print(len(paths), "bundles.", len(story), "Story.", len(battle), "Multiplayer.")
    print(Counter(rows[n]["mode"] for n in NAMES))
    for n in NAMES:
        if rows[n]["ref"] != n:
            print("Link", n, "->", rows[n]["ref"])
    for label, shipped in (("selectable", story | battle), ("other shared", paths.keys() - set(NAMES) - story - battle)):
        matches = defaultdict(list)
        for name in NAMES:
            for other in shipped:
                a, b = rows[name], rows[other]
                if a["layout"] == b["layout"]:
                    key = "geometry"
                    if a["entities"] == b["entities"]:
                        key = "geometry+entities" if a["rules"] != b["rules"] else "same gameplay fields"
                    matches[key].append((name, other))
        for key, pairs in matches.items():
            print(label, key, len(pairs), "pairs,", len({a for a, b in pairs}), "distinct extras")
            if key != "geometry":
                for a, b in pairs:
                    print(a, b)
    INDEX.write_text(json.dumps(rows, indent=2), encoding="utf8")
    return rows



def repair(name, level_env, data, entry_id, missing):
    # Several prototypes link to an unrelated board's information, or have
    # no information at all. Point the copy at our own preview slot.
    level = part(data, "GameField")
    obj = next(o for o in level_env.objects if data.get(o.path_id) is level)
    sample = UnityPy.load(str(bundles()["lavelle_constellation1_turnup"]))
    template = next(o for o in sample.objects if o.type.name == "MonoBehaviour"
                    and "GameField" in o.read_typetree())
    external = template.assets_file.externals[template.read_typetree()["Information"]["m_FileID"] - 1]
    files = obj.assets_file.externals
    if not any(f.path == external.path for f in files):
        files.append(external)
    file_id = next(i for i, f in enumerate(files, 1) if f.path == external.path)
    level["Information"] = {"m_FileID": file_id, "m_PathID": entry_id}
    level["ExtraScenes"] = [s for s in level["ExtraScenes"] if s["SceneName"] not in missing]
    if name == "level96_plane_12x9_wip_extended":
        # This beach level asks for a moon scene the game never loads.
        for scene in level["ExtraScenes"]:
            if scene["SceneName"] == "s_moon_cap_plane_12x9_a":
                scene["SceneName"] = "s_beach_cap_plane_12x9"
    obj.save_typetree(level)


def stage(name, repaired=False, missing=()):
    """A disposable build with its own Story entry, saves and log."""
    alternate = name == ALT
    if alternate:
        name = DOUBLE
    if name not in NAMES:
        raise ValueError("Choose an entry from the Mac-only list.")
    source = bundles()[name]
    dest = PREVIEW / "work/game"
    dest.mkdir(parents=True, exist_ok=True)
    for f in GAME.iterdir():
        if f.suffix.lower() in (".dll", ".exe"):
            shutil.copyfile(f, dest / f.name)
    # No hard links. Replacing a bundle in the preview must never change Story.
    marker = PREVIEW / "source.txt"
    path, env, objs, graphs = metadata()
    stamp = str(path.stat().st_mtime_ns)
    if not marker.exists() or marker.read_text() != stamp:
        shutil.copytree(GAME / DATA_DIR, dest / DATA_DIR, dirs_exist_ok=True)
        marker.write_text(stamp)
    last = PREVIEW / "modified.txt"
    if last.exists():
        previous = last.read_text()
        if previous in NAMES:
            old = bundles()[previous]
            shutil.copyfile(old, dest / old.relative_to(GAME))
        last.unlink()
    level_env = UnityPy.load(str(source))
    data = level_data(level_env)
    if name == DOUBLE:
        # The bundle contains two different levels with the same filename.
        # Expose only the selected entry to Unity's by-name lookup in this copy.
        obj = next(o for o in level_env.objects if o.type.name == "AssetBundle")
        manifest = obj.read_typetree()
        chosen = manifest["m_Container"][int(alternate)]
        manifest["m_Container"] = [chosen]
        obj.save_typetree(manifest)
        data = {k: v for k, v in data.items() if "GameField" not in v or k == chosen[1]["asset"]["m_PathID"]}
    level = part(data, "GameField")
    info = objs.get(level["Information"]["m_PathID"])
    graph = graphs[0].read_typetree()
    entry = next(n for n in graph["m_nodes"] if n["m_nodeID"] == graph["m_entryNodeID"])
    first = objs[entry["m_levelToPlay"]["m_PathID"]]
    slot = first.read_typetree()
    selected = info.read_typetree() if info else slot.copy()
    for k in ("m_gameModeType", "m_difficulty", "m_levelNameId", "m_levelNameFallback"):
        slot[k] = selected[k]
    slot["m_levelDefinitionName"] = name
    title = selected["m_levelNameFallback"] if info and selected["m_levelDefinitionName"].lower() == name else ""
    slot["m_levelNameFallback"] = (title or name) + (" WIP" if alternate else "") + (" (Repaired)" if repaired else "")
    slot["m_levelNameId"] = -1225125244
    first.save_typetree(slot)
    previews = next(path.parent.glob("metagamescreenshots-*"))
    write_preview(previews, dest / previews.relative_to(GAME), entry["m_iconZoomedIn"]["m_PathID"],
                  data[level["GameField"]["m_PathID"]], level["Setup"])
    (dest / path.relative_to(GAME)).write_bytes(env.file.save(packer="lz4"))
    target = dest / source.relative_to(GAME)
    if repaired:
        repair(name, level_env, data, first.path_id, missing)
    if repaired or name == DOUBLE:
        last.write_text(name)
        target.write_bytes(level_env.file.save(packer="lz4"))
    else:
        shutil.copyfile(source, target)
    return slot["m_gameModeType"]



def variants(rows):
    for name in sorted([*NAMES, ALT]):
        row = rows[name]
        incorrect = row["ref"] != (DOUBLE if name == ALT else name)
        title = row["title"] if not incorrect else ""
        if name == ALT:
            title += " WIP"
        notes = []
        if name == DROP:
            notes.append("Known crash")
        if row["missing"]:
            notes.append("Missing scenery")
        if incorrect:
            notes.append("Bad level link")
        if row["match"]:
            notes.append("Matches " + ", ".join(row["match"]))
        yield name, False, (title or name, row["mode"], name, " / ".join(notes))
        if row["missing"] or incorrect:
            note = "Load tested" if name == "level96_plane_12x9_wip_extended" else "Experimental"
            yield name, True, ((title or name) + " (Repaired)", row["mode"], name, note)


def choose(rows, args):
    import tkinter as tk
    from tkinter import ttk, messagebox

    window = tk.Tk()
    window.title("Re-United   /   Mac cut levels")
    window.geometry("1080x635")
    window.minsize(780, 430)
    frame = ttk.Frame(window, padding=16)
    frame.pack(fill="both", expand=True)
    ttk.Label(frame, text="Cut levels", font=("Segoe UI", 17, "bold")).pack(anchor="w")
    ttk.Label(frame, text="Some unfinished levels may not load, may crash or may be impossible. "
              "Your normal game and saves stay separate.").pack(anchor="w", pady=(2, 12))
    bar = ttk.Frame(frame)
    bar.pack(fill="x", pady=(0, 8))
    search = tk.StringVar()
    mode = tk.StringVar(value="All modes")
    ttk.Label(bar, text="Find").pack(side="left")
    box = ttk.Entry(bar, textvariable=search)
    box.pack(side="left", fill="x", expand=True, padx=8)
    ttk.Combobox(bar, values=("All modes", *MODES, "Unknown"), textvariable=mode,
                 state="readonly", width=16).pack(side="left")
    count = ttk.Label(bar, width=15, anchor="e")
    count.pack(side="right")
    body = ttk.Frame(frame)
    body.pack(fill="both", expand=True)
    tree = ttk.Treeview(body, columns=("Level", "Mode", "Identifier", "Notes"), show="headings",
                        selectmode="browse")
    for col, width in zip(tree["columns"], (280, 100, 300, 290)):
        tree.heading(col, text=col, anchor="w")
        tree.column(col, width=width, minwidth=60)
    scroll = ttk.Scrollbar(body, command=tree.yview)
    tree.configure(yscrollcommand=scroll.set)
    scroll.pack(side="right", fill="y")
    tree.pack(fill="both", expand=True)
    hint = ttk.Label(frame, wraplength=730)
    hint.pack(anchor="w", pady=8)
    status = ttk.Label(frame, text="Choose a level. The first launch creates a local copy.")
    status.pack(side="left")
    entries = list(variants(rows))

    def refresh(*_):
        tree.delete(*tree.get_children())
        for i, (_, _, fields) in enumerate(entries):
            if mode.get() in ("All modes", fields[1]) and search.get().casefold() in " ".join(fields).casefold():
                tree.insert("", "end", iid=str(i), values=fields)
        visible = tree.get_children()
        count.configure(text=f"{len(visible)} entries")
        if visible:
            tree.selection_set(visible[0])
        else:
            hint.configure(text="No matches")

    def selected(*_):
        if tree.selection():
            _, _, fields = entries[int(tree.selection()[0])]
            path = ("Multiplayer > Create a Game > Start" if fields[1] == "Battle" else
                    "Story Mode > first constellation > first planet > Play")
            hint.configure(text=fields[0] + "   /   " + fields[3] + "\n" + path)

    def play(*_):
        if button.instate(["disabled"]) or not tree.selection():
            return
        name, repaired, fields = entries[int(tree.selection()[0])]
        if name == DROP and not messagebox.askokcancel("Known crash", "This level crashed in testing. Try it anyway?"):
            return
        cmd = [sys.executable, __file__, "--level", name]
        if repaired:
            cmd.append("--repaired")
        if args.windowed:
            cmd.append("--windowed")
        if args.ip:
            cmd.extend(["--ip", args.ip])
        child = subprocess.Popen(cmd)
        button.state(["disabled"])
        status.configure(text="Preparing or playing " + fields[0] + ". Close the game to switch levels.")

        def watch():
            if child.poll() is None:
                window.after(500, watch)
            else:
                button.state(["!disabled"])
                status.configure(text="Ready" if not child.returncode else "Game stopped. See the console and work/cut/Player.log.")
        watch()

    button = ttk.Button(frame, text="Play selected level", command=play)
    button.pack(side="right")
    tree.bind("<<TreeviewSelect>>", selected)
    tree.bind("<Double-1>", play)
    tree.bind("<Return>", play)
    for variable in (search, mode):
        variable.trace_add("write", refresh)
    refresh()
    box.focus_set()
    window.mainloop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--level")
    parser.add_argument("--repaired", action="store_true")
    parser.add_argument("--audit", action="store_true")
    parser.add_argument("--windowed", action="store_true")
    parser.add_argument("--ip", type=local_ip, help="Optional trusted private LAN address for Battle hosting")
    args = parser.parse_args()
    if not DATA.is_file():
        parser.error("Run Windows setup first.")
    if args.audit or not INDEX.exists() or INDEX.stat().st_mtime_ns < DATA.stat().st_mtime_ns:
        print("Checking your local levels and scenes. This can take a minute.", flush=True)
        rows = audit()
    else:
        rows = json.loads(INDEX.read_text(encoding="utf8"))
    if args.audit:
        return 0
    if not args.level:
        return choose(rows, args)
    if not any((n, r) == (args.level, args.repaired) for n, r, _ in variants(rows)):
        parser.error("Unknown level or repair.")
    mode = stage(args.level, args.repaired, rows[args.level]["missing"])
    saves = PREVIEW / "saves"
    saves.mkdir(exist_ok=True)
    os.environ["CCR_SAVE_DIR"] = str(saves)
    flags = ["-logFile", str(PREVIEW / "Player.log")]
    if args.windowed:
        flags += ["-screen-fullscreen", "0", "-screen-width", "1280", "-screen-height", "720"]
    if mode == 2:
        print("Choose Multiplayer > Create a Game > Start.")
        return asyncio.run(host_game(args.ip or "127.0.0.1", PREVIEW, flags, level=args.level))
    print("Choose Story Mode > first constellation > first planet > Play.")
    return launch("127.0.0.1", PREVIEW, flags).wait()


if __name__ == "__main__":
    sys.exit(main())
