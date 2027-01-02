"""Every cut level that is added to 1.3.0 keeps SEGA's data, apart from the changes cut_import.py names.

Needs both games built: work/game (Mac 1.2.1) and a 1.3.0 game with the levels added, given with CCR_GAME_130 (its AssetBundles folder).
"""
import json
import os
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import cut_import as cut

MAC = ROOT / "work/game/ChuChu Rocket Universe_Data/StreamingAssets/AssetBundles/osx"
NEW = os.environ.get("CCR_GAME_130")


def parts(path, second):
    _, sf = cut.load(path)
    trees = {i: o.read_typetree() for i, o in cut.behaviours(sf).items()}
    listing = next(o for o in sf.objects.values() if o.type.name == "AssetBundle").read_typetree()
    levels = [e[1]["asset"]["m_PathID"] for e in listing["m_Container"] if "GameField" in trees.get(e[1]["asset"]["m_PathID"], {})]
    return sf, trees, levels[1 if second and len(levels) > 1 else 0]


def named(sf, link):
    """A link with the other file's name instead of its number, which differs between files."""
    return (sf.externals[link["m_FileID"] - 1].path.lower() if link["m_FileID"] else "", link["m_PathID"])


@unittest.skipUnless(NEW and MAC.is_dir(), "needs both built games")
class CutLevelData(unittest.TestCase):
    def test_levels_keep_their_data(self):
        old, new = cut.bundle_files(MAC / "level_definitions"), cut.bundle_files(Path(NEW) / "level_definitions")
        rules = worlds = timing = bosses = 0
        data = json.loads((Path(NEW) / "inapp_catalogue").read_text(encoding="utf8"))["m_bundleInfo"]
        scenes = {x["name"].lower() for e in data if e["name"].endswith("scenes") for x in e["assetList"]}
        skills = set()
        for boss in cut.BOSSES.values():
            sf, trees, level = parts(new[boss], False)
            skills.add(named(sf, trees[level]["AiConfiguration"]))
        for name in [*cut.NAMES, cut.SECOND]:
            with self.subTest(level=name):
                second = name == cut.SECOND
                a_file, a, level = parts(old[cut.DOUBLE if second else name], second)
                b_file, b, same = parts(new[name], False)
                self.assertEqual(level, same)
                for number, tree in a.items():                       # board, pieces and everything else in the file
                    if number != level:
                        part = json.loads(json.dumps(tree))
                        if "serializationData" in part:
                            filled = cut.fill_pieces(bytes(part["serializationData"]["SerializedBytes"]))
                            timing += list(filled) != part["serializationData"]["SerializedBytes"]
                            part["serializationData"]["SerializedBytes"] = list(filled)
                        self.assertEqual(part, b[number])
                was, now = a[level], b[level]
                self.assertEqual(was.keys(), now.keys())
                for key in was.keys() - {"Information", "ExtraScenes", "LevelConditions", "AssetConfiguration", "AiConfiguration", "BattleBossSetup"}:
                    self.assertEqual(was[key], now[key], key)
                if was["LevelConditions"]["m_PathID"]:
                    self.assertEqual(named(a_file, was["LevelConditions"]), named(b_file, now["LevelConditions"]))
                elif now["LevelConditions"]["m_PathID"]:
                    rules += 1
                    self.assertEqual(named(b_file, now["LevelConditions"]), cut.RULES)
                if was["AssetConfiguration"]["m_PathID"]:
                    self.assertEqual(named(a_file, was["AssetConfiguration"]), named(b_file, now["AssetConfiguration"]))
                else:
                    worlds += 1
                    self.assertEqual(named(b_file, now["AssetConfiguration"]), cut.MOON)
                if was["AiConfiguration"]["m_PathID"] or was["AiConfiguration"] == now["AiConfiguration"]:
                    self.assertEqual(was["AiConfiguration"]["m_PathID"], now["AiConfiguration"]["m_PathID"])
                    self.assertEqual(was["BattleBossSetup"].keys(), now["BattleBossSetup"].keys())
                    self.assertNotEqual(b[now["Information"]["m_PathID"]]["m_gameModeType"], 3)
                else:
                    bosses += 1
                    self.assertIn(named(b_file, now["AiConfiguration"]), skills)
                    self.assertEqual(was["BattleBossSetup"]["LevelTimeSec"], now["BattleBossSetup"]["LevelTimeSec"])
                for scene in now["ExtraScenes"]:
                    self.assertIn(scene["SceneName"].lower(), scenes)
                info = b[now["Information"]["m_PathID"]]
                self.assertEqual(info["m_levelDefinitionName"], name)
        print("levels that received the standard rules:", rules, "the Moon:", worlds, "filled pieces:", timing, "a boss:", bosses)
        self.assertEqual(bosses, 3)

    def test_other_files_are_untouched(self):
        data = json.loads((Path(NEW) / "inapp_catalogue").read_text(encoding="utf8"))["m_bundleInfo"]
        names = [b["name"] for b in data]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(len(next(b for b in data if b["name"] == cut.LIST)["assetList"]), 272)
        for b in data:
            if b["name"] != cut.LIST:
                self.assertTrue((Path(NEW) / b["filename"]).is_file(), b["filename"])


if __name__ == "__main__":
    unittest.main()
