"""Verify blob2020.py round-trip and validate ALL 314 iOS 1.3.0 shaders converted to GLES3 with NDK glslc.exe."""
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import blob2020 as B
import msl2glsl as G
import msl2hlsl as M
import lz4.block
import UnityPy

import build_android_relink

_HOST = {"win32": "windows", "linux": "linux", "darwin": "darwin"}[sys.platform]
_BT, _JAR, _CLANG, _EXT, _EXE = build_android_relink._android_tools()
GLSLC = _CLANG.parents[5] / f"shader-tools/{_HOST}-x86_64/glslc{_EXE}"
IPA_DATA = ROOT / "work/ipa/Payload/ChuChu.app/Data"
ANDROID_BUILTIN = ROOT / "work/unityandroid/player/Data/unity default resources"


def test_blob_roundtrip():
    checked = 0
    for label, fp, plat in [
        ("Android plat=9", ANDROID_BUILTIN, 9),
        ("iOS plat=14", IPA_DATA / "resources.assets", 14),
    ]:
        env = UnityPy.load(str(fp))
        for o in env.objects:
            if o.type.name != "Shader":
                continue
            t = o.read_typetree()
            if plat not in t.get("platforms", []):
                continue
            pi = t["platforms"].index(plat)
            cb = bytes(t["compressedBlob"])
            segs = [
                lz4.block.decompress(cb[o0 : o0 + c0], uncompressed_size=d0)
                for o0, c0, d0 in zip(t["offsets"][pi], t["compressedLengths"][pi], t["decompressedLengths"][pi])
            ]
            dec0 = segs[0]
            n = struct.unpack_from("<I", dec0, 0)[0]
            for k in range(n):
                eo, el, si = struct.unpack_from("<3I", dec0, 4 + 12 * k)
                raw = segs[si][eo : eo + el]
                parsed = B.parse_entry(raw)
                repacked = B.pack_entry(parsed)
                assert repacked == raw, f"{label} {t['m_ParsedForm']['m_Name']} entry {k} mismatch"
                checked += 1
    print(f"blob2020 round-trip OK: {checked} entries byte-identical")


def split_combined_glsl(combined: str) -> tuple[str, str]:
    m_v = re.search(r"#ifdef VERTEX\n(.*?)#endif\n#ifdef FRAGMENT\n", combined, re.S)
    m_f = re.search(r"#ifdef FRAGMENT\n(.*?)#endif\s*$", combined, re.S)
    assert m_v and m_f, "Missing VERTEX/FRAGMENT markers"
    return m_v.group(1), m_f.group(1)


def _validate_one(item):
    stage, src, sname = item
    # glslc compiles to SPIR-V, which requires >=310 es and explicit locations/bindings.
    # Rewrite version + auto-assign locations ONLY in the validator copy (Unity receives the real ES 3.00/3.10 GLSL).
    val_src = src.replace("#version 300 es", "#version 310 es", 1)
    # Assign synthetic layout(location=...) / binding=... for SPIR-V frontend checks
    loc = [0]
    def add_loc(m):
        idx = loc[0]
        loc[0] += 1
        return f"layout(location = {idx}) {m.group(0)}"
    val_src = re.sub(r"^(?:in|out|flat in|flat out) highp (?:vec\d?|ivec\d?|uvec\d?|bvec\d?|float|int|uint|bool)\b", add_loc, val_src, flags=re.M)
    uloc = [0]
    def add_uloc(m):
        idx = uloc[0]
        arr_m = re.search(r"\[(\d+)\]", m.group(0))
        uloc[0] += int(arr_m.group(1)) if arr_m else 1
        return f"layout(location = {idx}) {m.group(0)}"
    val_src = re.sub(r"^uniform (?:vec\d?|ivec\d?|uvec\d?|bvec\d?|float|int|uint|bool)\s+\w+(?:\[\d+\])?", add_uloc, val_src, flags=re.M)
    ub = [0]
    def add_ub(m):
        idx = ub[0]
        ub[0] += 1
        return f"layout(binding = {idx}, std140) uniform "
    val_src = re.sub(r"^layout\(std140\) uniform ", add_ub, val_src, flags=re.M)
    sb = [0]
    def add_sb(m):
        idx = sb[0]
        sb[0] += 1
        return f"layout(binding = {idx}) uniform highp sampler"
    val_src = re.sub(r"^uniform highp sampler", add_sb, val_src, flags=re.M)
    r = subprocess.run(
        [str(GLSLC), "--target-env=opengl", "-fshader-stage=" + stage, "-x", "glsl", "-", "-o", "-"],
        input=val_src.encode("utf-8"),
        capture_output=True,
    )
    if r.returncode != 0:
        err = r.stderr.decode("utf-8", errors="replace").strip()
        return sname, stage, err, val_src
    return None


def test_all_ios_shaders():
    unique_stages = {}  # (stage, glsl_src) -> shader_name
    sh_count = 0
    pair_count = 0
    conv_errors = []

    for fp in sorted(IPA_DATA.rglob("*")):
        if not fp.is_file() or fp.suffix in (".resS", ".resource", ".dat", ".json", ".config", ".xml", ".txt", ".bytes", ".dll"):
            continue
        try:
            with fp.open("rb") as fh:
                h = fh.read(16)
            if not (h.startswith(b"UnityFS") or fp.name in ("sharedassets0.assets", "sharedassets1.assets", "resources.assets", "unity_builtin_extra", "unity default resources")):
                continue
            env = UnityPy.load(str(fp))
        except Exception:
            continue
        for o in env.objects:
            if o.type.name != "Shader":
                continue
            t = o.read_typetree()
            if 14 not in t.get("platforms", []):
                continue
            sh_count += 1
            sname = t["m_ParsedForm"]["m_Name"]
            pi = t["platforms"].index(14)
            cb = bytes(t["compressedBlob"])
            entries = B.parse_platform_blobs(cb, t["offsets"][pi], t["compressedLengths"][pi], t["decompressedLengths"][pi])
            src_cache = {}
            def get_src(bi):
                if bi not in src_cache:
                    src_cache[bi] = G._extract_msl(entries[bi])
                return src_cache[bi]
            made_pairs = set()
            for ss in t["m_ParsedForm"]["m_SubShaders"]:
                for ps in ss["m_Passes"]:
                    pvs = ps["progVertex"]["m_SubPrograms"]
                    pfs = ps["progFragment"]["m_SubPrograms"]
                    if not pvs or not pfs:
                        continue
                    v_by_key = {}
                    v_by_tier = {}
                    for sp in pvs:
                        gk = frozenset(sp["m_GlobalKeywordIndices"])
                        lk = frozenset(sp["m_LocalKeywordIndices"])
                        tier = sp["m_ShaderHardwareTier"]
                        v_by_key[(tier, gk, lk)] = sp
                        v_by_tier.setdefault(tier, []).append((gk, lk, sp))
                    for fsp in pfs:
                        fgk = frozenset(fsp["m_GlobalKeywordIndices"])
                        flk = frozenset(fsp["m_LocalKeywordIndices"])
                        tier = fsp["m_ShaderHardwareTier"]
                        vsp = v_by_key.get((tier, fgk, flk))
                        if vsp is None:
                            cands = v_by_tier.get(tier) or v_by_tier.get(0) or []
                            best = None
                            best_score = (-1, -1)
                            for vgk, vlk, cand in cands:
                                if vgk <= fgk and vlk <= flk:
                                    sc = (len(vgk) + len(vlk), -(len(vgk ^ fgk) + len(vlk ^ flk)))
                                    if sc > best_score:
                                        best_score = sc
                                        best = cand
                            vsp = best if best is not None else pvs[0]
                        pk = (vsp["m_BlobIndex"], fsp["m_BlobIndex"])
                        if pk in made_pairs:
                            continue
                        made_pairs.add(pk)
                        pair_count += 1
                        try:
                            comb, _ = G.translate_pair(get_src(pk[0]), get_src(pk[1]))
                            vs, fs = split_combined_glsl(comb)
                            unique_stages.setdefault(("vertex", vs), sname)
                            unique_stages.setdefault(("fragment", fs), sname)
                        except Exception as exc:
                            conv_errors.append((sname, pk, str(exc)))

    print(f"Converted {sh_count} iOS shaders ({pair_count} unique pairs, {len(unique_stages)} unique GLSL stages), translate_errors={len(conv_errors)}")
    if conv_errors:
        cnt = Counter(e[2] for e in conv_errors)
        for msg, n in cnt.most_common(15):
            print(f"  TRANSLATE ERR {n}x: {msg[:160]}")
        sys.exit(1)

    # Validate unique GLSL stages with NDK glslc.exe!
    work = [(st, src, sn) for (st, src), sn in unique_stages.items()]
    fails = []
    with ThreadPoolExecutor(12) as ex:
        for res in ex.map(_validate_one, work):
            if res is not None:
                fails.append(res)

    print(f"glslc validation: {len(work) - len(fails)}/{len(work)} passed, {len(fails)} failed")
    if fails:
        # Group by normalized error line
        by_msg = Counter()
        samples = {}
        for sn, st, err, src in fails:
            first = next((ln for ln in err.splitlines() if "error:" in ln), err.splitlines()[0] if err else "?")
            norm = re.sub(r"<?stdin>?:\d+:\s*", "", first)
            by_msg[norm] += 1
            samples.setdefault(norm, (sn, st, err, src))
        for norm, n in by_msg.most_common(20):
            sn, st, err, src = samples[norm]
            print(f"\n  [{n}x] {norm}  (e.g. {sn} {st})")
            m = re.search(r"<?stdin>?:(\d+):", err)
            if m:
                ln_no = int(m.group(1))
                sl = src.splitlines()
                lo = max(0, ln_no - 3)
                hi = min(len(sl), ln_no + 2)
                for i in range(lo, hi):
                    print(f"    {i+1:4d}: {sl[i]}")
        sys.exit(1)


if __name__ == "__main__":
    test_blob_roundtrip()
    test_all_ios_shaders()
    print("ALL MSL2GLSL TESTS PASSED")
