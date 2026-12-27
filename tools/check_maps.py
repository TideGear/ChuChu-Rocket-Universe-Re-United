"""Compare the installed player's selectable boards with an extracted iOS app."""
from pathlib import Path
import argparse
from collections import Counter
import re

import UnityPy
from lan_server import DATA, Server
from cut_levels import NAMES, bundles, level_data, part


def boards(folder):
    return {re.sub(r"-[0-9]+$", "", p.name.lower()) for p in folder.iterdir() if p.is_file()}


def check(ios):
    mac = DATA.parents[1] / "AssetBundles/osx"
    levels = boards(mac / "level_definitions")
    shared = boards(ios / "Data/Raw/AssetBundles/ios/level_definitions")
    env = UnityPy.load(str(next((mac / "metagame").glob("metagamedata-*"))))
    objects = {o.path_id: o for o in env.objects}

    def lookup(ref):
        assert ref["m_FileID"] == 0
        return objects[ref["m_PathID"]].read_typetree()

    root = next(o.read_typetree() for o in env.objects if o.type.name == "MonoBehaviour"
                and o.peek_name() == "MetagameData")
    story = []
    graphs = 0
    for zone in root["m_zones"]:
        for graph in lookup(zone)["m_graphs"]:
            graph = lookup(graph)
            if graph["m_hiddenFromMetaGame"]:
                continue
            graphs += 1
            for node in graph["m_nodes"]:
                ref = node["m_levelToPlay"]
                if ref["m_PathID"]:
                    story.append(lookup(ref)["m_levelDefinitionName"].lower())
    battle = {s for pack in Server(DATA.read_bytes()).packs.values() for s in pack}
    print("Mac", len(levels), "iOS", len(shared), "Mac-only", len(levels - shared))
    print("Zones", len(root["m_zones"]), "graphs", graphs, "story", len(story), "unique", len(set(story)))
    print("Multiplayer", len(battle))
    if levels - shared != set(NAMES):
        raise ValueError("Mac-only index does not match these editions")
    modes = Counter()
    labels = ["Puzzle", "Challenge", "Battle", "Boss Battle"]
    paths = bundles()
    for name in levels - shared:
        level = part(level_data(UnityPy.load(str(paths[name]))), "GameField")
        info = objects.get(level["Information"]["m_PathID"])
        modes[labels[info.read_typetree()["m_gameModeType"]] if info else "Unknown"] += 1
    print("Mac-only modes", modes)
    for label, names in (("Story", set(story)), ("Multiplayer", battle)):
        print(label, "missing on Mac", sorted(names - levels))
        print(label, "Mac-only", sorted((names & levels) - shared))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ios", type=Path)
    check(parser.parse_args().ios)
