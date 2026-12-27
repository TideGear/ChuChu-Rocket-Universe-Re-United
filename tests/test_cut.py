"""Check the complete local extras index, generated diagrams and serialized repair copies."""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from cut_levels import (ALT, DOUBLE, INDEX, NAMES, UnityPy, bundles, metadata,
                        level_data, part, repair, variants)
from board_preview import render

rows = json.loads(INDEX.read_text(encoding="utf8"))
items = list(variants(rows))
originals = {name for name, repaired, _ in items if not repaired}
assert originals == set(NAMES) | {ALT}
assert not any(rows[n]["selectable"] for n in originals)
paths = bundles()
_, _, objs, graphs = metadata()
graph = graphs[0].read_typetree()
entry = next(n for n in graph["m_nodes"] if n["m_nodeID"] == graph["m_entryNodeID"])
slot = entry["m_levelToPlay"]["m_PathID"]
for name, repaired, fields in items:
    source = paths[DOUBLE if name == ALT else name]
    env = UnityPy.load(str(source))
    data = level_data(env)
    key = [i for i, t in data.items() if "GameField" in t][int(name == ALT)]
    data = {k: t for k, t in data.items() if "GameField" not in t or k == key}
    level = part(data, "GameField")
    if not repaired:
        image = render(data[level["GameField"]["m_PathID"]], level["Setup"])
        assert image.getbbox(), name
        continue
    assert fields[0].endswith(" (Repaired)")
    repair(name, env, data, slot, rows[name]["missing"])
    copy = level_data(UnityPy.load(env.file.save(packer="lz4")))[key]
    assert copy["Information"]["m_PathID"] == slot
    assert not any(s["SceneName"] in rows[name]["missing"] for s in copy["ExtraScenes"])
print(len(originals), "previews,", len(items) - len(originals), "serialized copies checked")
