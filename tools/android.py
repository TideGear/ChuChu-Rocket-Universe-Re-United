"""Prepare an experimental native board reader/renderer/simulator and local board data, without an APK or device access."""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile

from source import bundle

ROOT = Path(__file__).resolve().parents[1]
HEADER = struct.Struct("<4s9I10i3f")
TILE = struct.Struct("<9f8i")
FENCE = struct.Struct("<3i")
BRIDGE = struct.Struct("<3i")
ENTITY = struct.Struct("<2H7if")
SPAWN = struct.Struct("<3if")
CONDITION = struct.Struct("<6BH5i")
IOS_CODE = "Frameworks/UnityFramework.framework/UnityFramework"

ENTITY_KINDS = {
    "EntityChuChuDef": 1,
    "EntityGoldenChuChuDef": 2,
    "EntityPinkChuChuDef": 3,
    "EntityKapuKapuDef": 4,
    "EntityDestinationRocketDef": 5,
    "EntityArrowDef": 6,
    "EntitySpawnerDef": 7,
    "EntityBattleSpawnerDef": 8,
    "EntityTeleportDef": 9,
    "EntityMouseHoleDef": 10,
    "EntitySpringboardDef": 11,
    "EntityTrampolineDef": 12,
    "EntityHazardVoidDef": 13,
    "EntityHazardSpikesDef": 14,
    "EntityBarrierDef": 15,
    "EntityObstructionDef": 16,
    "EntityTileGateDef": 17,
    "EntityPermanentSwitchDef": 18,
    "EntitySprungSwitchDef": 19,
    "EntityToggleSwitchDef": 20,
    "EntitySharedParameterSwitchDef": 21,
    "EntityLockSwitchDef": 22,
    "EntityBarrierLockSwitchDef": 23,
    "EntityItemKeyDef": 24,
    "EntityItemBonusDef": 25,
    "EntityItemInstantBonusDef": 26,
    "EntityItemInstantCreditDef": 27,
}


def ndk_compiler():
    host = {"win32": "windows", "linux": "linux", "darwin": "darwin"}[sys.platform]
    sdk = Path(os.getenv("ANDROID_HOME") or os.getenv("ANDROID_SDK_ROOT")
               or Path(os.getenv("LOCALAPPDATA", ".")) / "Android/Sdk")
    folders = sorted((sdk / "ndk").glob("*"), key=lambda p: tuple(map(int, re.findall(r"\d+", p.name))),
                     reverse=True)
    if os.getenv("ANDROID_NDK_HOME"):
        folders.insert(0, Path(os.environ["ANDROID_NDK_HOME"]))
    for folder in folders:
        path = folder / "toolchains/llvm/prebuilt" / (host + "-x86_64") / "bin"
        compiler = path / ("clang++.exe" if host == "windows" else "clang++")
        if compiler.is_file():
            return compiler
    return None


def check(app):
    with bundle(app) as (read, mac):
        binary = read("Contents/Frameworks/GameAssembly.dylib" if mac else IOS_CODE, 128 << 20)
        if len(binary) < 32 or binary[:4] != b"\xcf\xfa\xed\xfe":
            raise ValueError("Expected a thin 64-bit Mach-O image.")
        arch = {0x1000007: "x86_64", 0x100000c: "arm64"}.get(struct.unpack_from("<I", binary, 4)[0])
        if arch != ("x86_64" if mac else "arm64"):
            raise ValueError("Unsupported game architecture.")
        data = "Contents/Resources/Data/" if mac else "Data/"
        managers = read(data + "globalgamemanagers", 16 << 20)
        version = re.search(rb"20\d\d\.\d+\.\d+f\d+\x00", managers[:128])
        meta = read(data + ("il2cpp_data/" if mac else "Managed/") + "Metadata/global-metadata.dat", 64 << 20)
        if not version or len(meta) < 8 or meta[:4] != b"\xaf\x1b\xb1\xfa":
            raise ValueError("Unsupported Unity player or IL2CPP metadata.")
        compiler = ndk_compiler()
        return dict(source_cpu=arch, unity=version[0][:-1].decode(),
                    metadata=struct.unpack_from("<I", meta, 4)[0],
                    target="arm64-v8a", ndk=str(compiler) if compiler else "missing",
                    code_port="x64 gameplay needs an ARM64 implementation" if mac else
                              "ARM64 UnityFramework still depends on the iOS player",
                    apk=False)


def bundle_files(app, subdir):
    if app.is_dir():
        base = ("Contents/Resources/Data/StreamingAssets/AssetBundles/osx" if (app / "Contents").is_dir()
                else "Data/Raw/AssetBundles/ios")
        folder = app / base / subdir
        if folder.is_dir():
            for path in sorted(folder.iterdir()):
                if path.is_file() and path.stat().st_size <= 32 << 20:
                    yield path.name, path.read_bytes()
    else:
        pattern = re.compile(r"Payload/[^/]+\.app/Data/Raw/AssetBundles/ios/" + re.escape(subdir) + r"/([^/]+)$")
        with zipfile.ZipFile(app) as ipa:
            for entry in sorted(ipa.infolist(), key=lambda e: e.filename):
                match = pattern.fullmatch(entry.filename)
                if match and entry.file_size <= 32 << 20:
                    yield match.group(1), ipa.read(entry)


def levels(app):
    yield from bundle_files(app, "level_definitions")


class OdinReader:
    """Minimal Sirenix Odin binary reader (BinaryEntryType 1..51) for GameEntities."""

    NAMED = frozenset((1, 3, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 43, 45, 50))

    def __init__(self, data: bytes):
        self.d = data
        self.p = 0
        self.types = {}

    def _u8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def _i32(self):
        v, = struct.unpack_from("<i", self.d, self.p)
        self.p += 4
        return v

    def _i64(self):
        v, = struct.unpack_from("<q", self.d, self.p)
        self.p += 8
        return v

    def _str(self):
        flag = self._u8()
        n = self._i32()
        if flag == 0:
            raw = self.d[self.p:self.p + n]
            self.p += n
            return raw.decode("utf-8", "replace")
        if flag == 1:
            raw = self.d[self.p:self.p + n * 2]
            self.p += n * 2
            return raw.decode("utf-16le", "replace")
        raise ValueError(f"Unsupported Odin string flag {flag}")

    def _type(self):
        op = self._u8()
        if op == 47:
            tid = self._i32()
            name = self._str()
            self.types[tid] = name
            return name
        if op == 48:
            return self.types.get(self._i32())
        if op == 46:
            return None
        raise ValueError(f"Unexpected Odin type opcode {op}")

    def read_body(self):
        obj = {}
        items = []
        while self.p < len(self.d):
            op = self._u8()
            if op == 5:
                return items if (items and not obj) else (dict(obj, _items=items) if items else obj)
            if op == 7:
                continue
            if op == 49:
                return obj
            name = self._str() if op in self.NAMED else None
            if op in (1, 2):
                tn = self._type()
                self._i32()
                val = self.read_body()
                if isinstance(val, dict):
                    val["_type"] = tn
            elif op in (3, 4):
                tn = self._type()
                val = self.read_body()
                if isinstance(val, dict):
                    val["_type"] = tn
            elif op == 6:
                self._i64()
                continue
            elif op == 8:
                cnt, esz = self._i32(), self._i32()
                raw = self.d[self.p:self.p + cnt * esz]
                self.p += cnt * esz
                items.append(list(struct.unpack(f"<{cnt}i", raw)) if esz == 4 else raw)
                continue
            elif op in (9, 10, 11, 12, 23, 24):
                val = self._i32()
            elif op in (13, 14, 35, 36, 41, 42):
                val = self.d[self.p:self.p + 16]
                self.p += 16
            elif op in (15, 16):
                val, = struct.unpack_from("<b", self.d, self.p)
                self.p += 1
            elif op in (17, 18):
                val = self._u8()
            elif op in (19, 20):
                val, = struct.unpack_from("<h", self.d, self.p)
                self.p += 2
            elif op in (21, 22, 37, 38):
                val, = struct.unpack_from("<H", self.d, self.p)
                self.p += 2
            elif op in (25, 26):
                val, = struct.unpack_from("<I", self.d, self.p)
                self.p += 4
            elif op in (27, 28):
                val = self._i64()
            elif op in (29, 30):
                val, = struct.unpack_from("<Q", self.d, self.p)
                self.p += 8
            elif op in (31, 32):
                val, = struct.unpack_from("<f", self.d, self.p)
                self.p += 4
            elif op in (33, 34):
                val, = struct.unpack_from("<d", self.d, self.p)
                self.p += 8
            elif op in (39, 40, 50, 51):
                val = self._str()
            elif op in (43, 44):
                val = bool(self._u8())
            elif op in (45, 46):
                val = None
            else:
                raise ValueError(f"Unsupported Odin opcode {op}")
            if name is not None:
                obj[name] = val
            else:
                items.append(val)
        return items if (items and not obj) else obj


def _flat_ints(val):
    if not val:
        return []
    if isinstance(val, list) and val and isinstance(val[0], list):
        return [int(x) for x in val[0]]
    return [int(x) for x in val] if isinstance(val, list) else []


def encode_board(field, level_def, ent_mb, mode, cond_def):
    nodes = field["GameFieldNodes"]
    if not 0 < len(nodes) <= 65536:
        raise ValueError("Invalid board size")
    ncount = len(nodes)
    fences = []
    for f in field.get("GameFieldFences", ()):
        a, b, t = int(f["NodeId"]), int(f["NeighbourNodeId"]), int(f["Type"])
        if 0 <= a < ncount and 0 <= b < ncount:
            fences.append((a, b, t))
    bridges = []
    bridge_nodes = []
    for br in field.get("GameFieldBridges", ()):
        ids = [int(x) for x in br.get("NodeIds", ()) if 0 <= int(x) < ncount]
        if ids:
            bridges.append((len(bridge_nodes), len(ids), int(br["Type"])))
            bridge_nodes.extend(ids)

    entities = []
    spawns = []
    path_nodes = []
    if ent_mb:
        sd = ent_mb.get("serializationData", {})
        if sd.get("SerializedFormat", 0) != 0:
            raise ValueError("Unsupported GameEntities serialization format")
        raw_bytes = bytes(sd.get("SerializedBytes", ()))
        parsed = OdinReader(raw_bytes).read_body() if raw_bytes else {}
        defs = parsed.get("m_entityDefinitions", [])
        if isinstance(defs, dict):
            defs = defs.get("_items", [])
        for ed in defs or ():
            if not isinstance(ed, dict):
                continue
            cls = (ed.get("_type") or "").split(",")[0].rsplit(".", 1)[-1]
            kind = ENTITY_KINDS.get(cls, 0)
            flags = 0
            if ed.get("ActiveInGame"): flags |= 1 << 0
            if ed.get("OneStarSolution"): flags |= 1 << 1
            if ed.get("TwoStarSolution"): flags |= 1 << 2
            if ed.get("ThreeStarSolution"): flags |= 1 << 3
            if ed.get("m_initialStateOn") or ed.get("m_initalStateOn"): flags |= 1 << 4
            if ed.get("m_onlyIfFacing"): flags |= 1 << 5
            if ed.get("m_removeItem"): flags |= 1 << 6
            if ed.get("m_invertLogic"): flags |= 1 << 7
            if ed.get("m_destructible"): flags |= 1 << 8
            if ed.get("staticHazard"): flags |= 1 << 9
            node_id = int(ed.get("NodeId", -1))
            if not (-1 <= node_id < ncount):
                node_id = -1
            direction = int(ed.get("Direction", 0))
            target_node = -1
            param0 = 0
            param1 = 0
            extra_start = 0
            extra_count = 0
            radius = float(ed.get("m_collisionRadius", 0.0) or 0.0)
            if kind == 5:  # DestinationRocket
                param0 = int(ed.get("Capacity", 0))
                param1 = int(ed.get("TeamId", 0))
            elif kind == 6:  # Arrow
                param0 = int(ed.get("PlayerColourId", 0))
                param1 = int(ed.get("InventoryType", 0))
            elif kind == 7:  # Spawner
                param0 = int(ed.get("RandomSeed", 0))
                insts = ed.get("Instructions") or []
                if isinstance(insts, dict):
                    insts = insts.get("_items", [])
                extra_start = len(spawns)
                for ins in insts:
                    if isinstance(ins, dict):
                        spawns.append((int(ins.get("UnitType", 0)), int(ins.get("Count", 0)),
                                       1 if ins.get("Repeat") else 0, float(ins.get("StartTime", 0.0) or 0.0)))
                extra_count = len(spawns) - extra_start
            elif kind == 9:  # Teleport
                td = ed.get("m_teleportDef") or {}
                tn = int(td.get("m_targetNodeId", -1))
                target_node = tn if -1 <= tn < ncount else -1
                param0 = int(td.get("m_turns", 0))
                param1 = int(ed.get("m_exitDirection", 0))
            elif kind == 10:  # MouseHole
                md = ed.get("m_mouseHoleDef") or {}
                tn = int(md.get("m_targetNodeId", -1))
                target_node = tn if -1 <= tn < ncount else -1
                param0 = int(md.get("m_targetEnterDirection", 0))
                param1 = int(ed.get("m_exitDirection", 0))
            elif kind == 11:  # Springboard
                tr = ed.get("m_trajectory") or {}
                pts = [x for x in _flat_ints(tr.get("m_path")) if 0 <= x < ncount]
                extra_start = len(path_nodes)
                path_nodes.extend(pts)
                extra_count = len(pts)
                param0 = int(tr.get("m_turns", 0))
            elif kind == 12:  # Trampoline
                extra_start = len(path_nodes)
                for key_tr in ("m_trajectoryForward", "m_trajectoryRight", "m_trajectoryBack", "m_trajectoryLeft"):
                    tr = ed.get(key_tr) or {}
                    pts = [x for x in _flat_ints(tr.get("m_path")) if 0 <= x < ncount]
                    if pts:
                        path_nodes.extend(pts)
                        param0 = int(tr.get("m_turns", 0))
                extra_count = len(path_nodes) - extra_start
            elif kind == 16:  # Obstruction
                param0 = int(ed.get("m_unitType", 0))
            elif kind == 17:  # TileGate
                param0 = int(ed.get("m_targetHeight", 0))
            elif kind in (26, 27):  # Instant items
                param0 = int(ed.get("m_collectUnit", 0))
            entities.append((kind, flags, node_id, direction, target_node, param0, param1,
                             extra_start, extra_count, radius))

    conditions = []
    if cond_def:
        for tier, key_c in ((1, "m_ConditionsSuccess1Star"), (2, "m_ConditionsSuccess2Star"),
                            (3, "m_ConditionsSuccess3Star"), (0, "m_ConditionsFail")):
            for c in cond_def.get(key_c, ()) or ():
                conditions.append((
                    tier, int(c.get("ConditionType", 0)) & 0xff, int(c.get("UnitType", 0)) & 0xff,
                    int(c.get("ItemType", 0)) & 0xff, int(c.get("NegativeUnitType", 0)) & 0xff,
                    1 if c.get("InvertCondition") else 0, 0,
                    int(c.get("Count", 0)), int(c.get("PercentageLoss", 0)),
                    int(c.get("MessageTypeCompare1", 0)), int(c.get("MessageTypeCompare2", 0)),
                    int(c.get("MessageTypeEvaluate", 0)),
                ))

    setup = level_def.get("Setup", {}) if level_def else {}
    boss = level_def.get("BattleBossSetup", {}) if level_def else {}
    arrows = [int(setup.get(k, 0)) for k in (
        "m_forwardArrowCount", "m_backwardArrowCount", "m_leftArrowCount",
        "m_rightArrowCount", "m_anyDirectionArrowCount")]
    cam_flags = 0
    cam_pos = (0.0, 0.0, 0.0)
    if setup.get("m_cameraSnapshotIsSet"):
        cam_flags |= 1
        v = setup["m_cameraSnapshotPosition"]
        cam_pos = (float(v["x"]), float(v["y"]), float(v["z"]))
    elif setup.get("m_cameraPositionIsOverriden"):
        cam_flags |= 2
        v = setup["m_cameraPosition"]
        cam_pos = (float(v["x"]), float(v["y"]), float(v["z"]))

    out = bytearray(HEADER.pack(
        b"CCR2", ncount, len(fences), len(bridges), len(bridge_nodes),
        len(entities), len(spawns), len(path_nodes), len(conditions),
        int(mode) if mode in range(4) else 255,
        *arrows, int(boss.get("LevelTimeSec", 0)),
        int(boss.get("ScoreDifference2Stars", 0)), int(boss.get("ScoreDifference3Stars", 0)),
        int(field.get("Seed", 0)), cam_flags, *cam_pos,
    ))
    for i, node in enumerate(nodes):
        exits = node["Exits"]
        if node["Id"] != i or len(exits) != 4 or any(e < -1 or e >= ncount for e in exits):
            raise ValueError("Unsupported tile links")
        vectors = [node[k][axis] for k in ("Pos", "Normal", "Direction") for axis in "xyz"]
        out.extend(TILE.pack(*vectors, *exits, node["Height"], node["RampExit"],
                             node["NodeType"], node["VisualVariant"]))
    for f in fences:
        out.extend(FENCE.pack(*f))
    for b in bridges:
        out.extend(BRIDGE.pack(*b))
    if bridge_nodes:
        out.extend(struct.pack(f"<{len(bridge_nodes)}i", *bridge_nodes))
    for e in entities:
        out.extend(ENTITY.pack(*e))
    for s in spawns:
        out.extend(SPAWN.pack(*s))
    if path_nodes:
        out.extend(struct.pack(f"<{len(path_nodes)}i", *path_nodes))
    for c in conditions:
        out.extend(CONDITION.pack(*c))
    return out


def prepare(app, platform):
    try:
        import UnityPy
    except ImportError:
        raise ValueError("Install requirements.txt into this Python environment first.") from None
    compiler = ndk_compiler()
    if not compiler:
        raise ValueError("Set ANDROID_NDK_HOME to the installed Android NDK.")
    out = ROOT / "work/android" / platform
    out.mkdir(parents=True, exist_ok=True)
    lib = out / "libccrboard.so"
    subprocess.run([compiler, "--target=aarch64-linux-android26", "-std=c++20", "-O2", "-shared", "-fPIC",
                    "-fvisibility=hidden", "-static-libstdc++", "-Wl,-z,max-page-size=16384",
                    ROOT / "src/board.cpp", ROOT / "src/touch.cpp", ROOT / "src/portable_lan.cpp",
                    ROOT / "src/android_jni.cpp", "-landroid", "-llog", "-o", lib], check=True)
    with lib.open("rb") as stream:
        header = stream.read(20)
        if header[:6] != b"\x7fELF\x02\x01" or header[16:20] != b"\x03\0\xb7\0":
            raise ValueError("Unexpected Android native library format.")

    # Load single-edition metadata, Story graph order, and level conditions strictly from `app` alone.
    meta = {}
    story_order = {}
    for name, raw in bundle_files(app, "metagame"):
        if name.lower().startswith("metagamedata-"):
            env = UnityPy.load(raw)
            objs = {}
            graphs = []
            for o in env.objects:
                if o.type.name == "MonoBehaviour":
                    d = o.read_typetree()
                    objs[o.path_id] = d
                    if "m_gameModeType" in d:
                        meta[o.path_id] = (int(d["m_gameModeType"]), d.get("m_levelNameFallback") or "")
                    if "m_graphs" in d:
                        graphs.extend(g["m_PathID"] for g in d.get("m_graphs", ()) if g.get("m_PathID"))
            idx = 0
            for gid in graphs:
                g = objs.get(gid) or {}
                for node in g.get("m_nodes", ()) or ():
                    lpid = node.get("m_levelToPlay", {}).get("m_PathID", 0)
                    ldef = objs.get(lpid) or {}
                    lname = (ldef.get("m_levelDefinitionName") or "").lower()
                    if lname and lname not in story_order:
                        story_order[lname] = idx
                        idx += 1
    conds = {}
    for name, raw in bundle_files(app, "game"):
        if name.lower().startswith("definition_assets-"):
            env = UnityPy.load(raw)
            for o in env.objects:
                if o.type.name == "MonoBehaviour":
                    d = o.read_typetree()
                    if "m_levelConditionsDefinition" in d:
                        conds[o.path_id] = d["m_levelConditionsDefinition"]

    seen = set()
    totals = [0, 0, 0, 0, 0]  # tiles, fences, bridges, entities, conditions
    board_count = 0
    manifest_boards = []
    temp = out / "boards.tmp"
    with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, raw in levels(app):
            key = re.sub(r"-[0-9]+$", "", name.lower())
            if not re.fullmatch(r"[a-z0-9_ -]+", key) or key in seen:
                raise ValueError("Unsupported or duplicate level identifier " + key)
            env = UnityPy.load(raw)
            fields = {o.path_id: o.read_typetree() for o in env.objects if o.type.name == "MonoBehaviour"}
            lvs = [(pid, d) for pid, d in sorted(fields.items()) if "GameField" in d]
            if not lvs:
                raise ValueError("No tile graph in " + name)
            for i, (_, lv) in enumerate(lvs):
                field = fields[lv["GameField"]["m_PathID"]]
                ent_pid = lv.get("GameEntities", {}).get("m_PathID", 0)
                ent_mb = fields.get(ent_pid)
                info_pid = lv.get("Information", {}).get("m_PathID", 0)
                cond_pid = lv.get("LevelConditions", {}).get("m_PathID", 0)
                mode, title = meta.get(info_pid, (255, ""))
                blob = encode_board(field, lv, ent_mb, mode, conds.get(cond_pid))
                fname = key + (f".{i+1}" if i else "") + ".board"
                archive.writestr(fname, blob)
                hdr = HEADER.unpack_from(blob, 0)
                totals[0] += hdr[1]
                totals[1] += hdr[2]
                totals[2] += hdr[3]
                totals[3] += hdr[5]
                totals[4] += hdr[8]
                board_count += 1
                is_story = key in story_order and i == 0
                manifest_boards.append({
                    "file": fname,
                    "title": title or key,
                    "mode": mode if mode in range(4) else 255,
                    "story": is_story,
                    "order": story_order.get(key, 100000),
                    "tiles": hdr[1],
                    "entities": hdr[5],
                })
            seen.add(key)
        if not seen:
            raise ValueError("No level definitions found")
        manifest_boards.sort(key=lambda b: (0 if b["story"] else 1, b["order"], b["file"]))
        archive.writestr("manifest.json", json.dumps({"edition": platform, "boards": manifest_boards}, indent=2))
    temp.replace(out / "boards.zip")
    print(f"{len(seen)} bundles, {board_count} boards, {totals[0]} tiles, {totals[1]} fences, "
          f"{totals[2]} bridges, {totals[3]} entities, {totals[4]} conditions in {out}")
    print("Local development files only. Do not distribute the extracted data.")
    return 0


def _android_sdk():
    sdk = Path(os.getenv("ANDROID_HOME") or os.getenv("ANDROID_SDK_ROOT")
               or Path(os.getenv("LOCALAPPDATA", ".")) / "Android/Sdk")
    ver_key = lambda p: tuple(map(int, re.findall(r"\d+", p.name)))
    bt_dirs = sorted((sdk / "build-tools").glob("*"), key=ver_key, reverse=True)
    ext = ".bat" if sys.platform == "win32" else ""
    exe = ".exe" if sys.platform == "win32" else ""
    bt = next((d for d in bt_dirs if (d / f"aapt2{exe}").is_file() and (d / f"d8{ext}").is_file()
               and (d / f"zipalign{exe}").is_file() and (d / f"apksigner{ext}").is_file()), None)
    pl_dirs = sorted((sdk / "platforms").glob("android-*"), key=ver_key, reverse=True)
    jar = next((d / "android.jar" for d in pl_dirs if (d / "android.jar").is_file()), None)
    if not bt or not jar:
        raise ValueError(f"Android SDK build-tools/platform not found under {sdk}")
    return bt, jar, ext, exe


def build_apk(app, platform):
    prepare(app, platform)
    bt, android_jar, ext, exe = _android_sdk()
    javac = shutil.which("javac")
    keytool = shutil.which("keytool")
    if not javac or not keytool:
        raise ValueError("JDK tools (javac, keytool) not found on PATH.")

    out = ROOT / "work/android" / platform
    stage = out / "apk_build"
    if stage.exists():
        shutil.rmtree(stage)
    classes = stage / "classes"
    dex_dir = stage / "dex"
    assets_dir = stage / "assets"
    classes.mkdir(parents=True)
    dex_dir.mkdir(parents=True)
    assets_dir.mkdir(parents=True)
    shutil.copyfile(out / "boards.zip", assets_dir / "boards.zip")

    java_srcs = sorted((ROOT / "android/src").rglob("*.java"))
    subprocess.run([javac, "--release", "11", "-classpath", str(android_jar),
                    "-d", str(classes), *map(str, java_srcs)], check=True)
    class_files = sorted(classes.rglob("*.class"))
    subprocess.run([str(bt / f"d8{ext}"), "--min-api", "26", "--lib", str(android_jar),
                    "--output", str(dex_dir), *map(str, class_files)], check=True)

    unaligned = stage / "unaligned.apk"
    aligned = stage / "aligned.apk"
    subprocess.run([str(bt / f"aapt2{exe}"), "link",
                    "--manifest", str(ROOT / "android/AndroidManifest.xml"),
                    "-I", str(android_jar),
                    "-A", str(assets_dir),
                    "-0", "zip",
                    "-o", str(unaligned)], check=True)

    # Append classes.dex (deflated) and libccrboard.so (STORED uncompressed for 16 KB ELF mmap)
    with zipfile.ZipFile(unaligned, "a") as apk:
        apk.write(dex_dir / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        apk.write(out / "libccrboard.so", "lib/arm64-v8a/libccrboard.so", compress_type=zipfile.ZIP_STORED)

    subprocess.run([str(bt / f"zipalign{exe}"), "-f", "-P", "16", "4",
                    str(unaligned), str(aligned)], check=True)

    keystore = ROOT / "work/android/debug.keystore"
    if not keystore.is_file():
        subprocess.run([keytool, "-genkeypair", "-keystore", str(keystore),
                        "-storepass", "android", "-keypass", "android",
                        "-alias", "androiddebugkey", "-keyalg", "RSA", "-keysize", "2048",
                        "-validity", "10000", "-dname", "CN=ReUnited Debug,O=Local,C=US"], check=True)

    apk_out = out / f"ReUnited-{platform}.apk"
    subprocess.run([str(bt / f"apksigner{ext}"), "sign",
                    "--ks", str(keystore), "--ks-pass", "pass:android", "--key-pass", "pass:android",
                    "--out", str(apk_out), str(aligned)], check=True)
    subprocess.run([str(bt / f"zipalign{exe}"), "-c", "-P", "16", "4", str(apk_out)], check=True)
    subprocess.run([str(bt / f"apksigner{ext}"), "verify", "--verbose", str(apk_out)], check=True)
    print(f"Built signed 16KB-aligned APK: {apk_out} ({apk_out.stat().st_size} bytes)")
    print("Local private build only. Do not distribute. Not installed to any device.")
    return 0
