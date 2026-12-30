"""Host-only verification for Stage 2A/2B (iOS 1.3.0 UnityFramework -> Android ARM64 APK + converted assets).

Does NOT touch or install to any connected phone.
"""
from concurrent.futures import ProcessPoolExecutor
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_android_relink
import convert_ios_android
import recomp_ios_android
from test_native_patchers import check_untrue_texts

WORK = ROOT / "work"
OUT_DIR = WORK / "android_relink"
IOS_DATA = WORK / "ipa/Payload/ChuChu.app/Data"
UF_PATH = WORK / "ipa/Payload/ChuChu.app/Frameworks/UnityFramework.framework/UnityFramework"
LIBIL2CPP = OUT_DIR / "libil2cpp.so"
LIBRT = OUT_DIR / "libccr_android_rt.so"
REPORT = OUT_DIR / "relink_report.json"
CONV_REPORT = OUT_DIR / "conversion_report.json"
ASSETS_DIR = OUT_DIR / "assets"
APK_PATH = OUT_DIR / "ReUnited-Android-Real.apk"
LIBUNITY = WORK / "unityandroid/player/Variations/il2cpp/Release/Libs/arm64-v8a/libunity.so"
LIBMAIN = WORK / "unityandroid/player/Variations/il2cpp/Release/Libs/arm64-v8a/libmain.so"
_BT, _ANDROID_JAR, CLANGXX, _EXT, _EXE = build_android_relink._android_tools()
NDK_BIN = CLANGXX.parent
READELF = NDK_BIN / f"llvm-readelf{_EXE}"
NM = NDK_BIN / f"llvm-nm{_EXE}"
DWARFDUMP = NDK_BIN / f"llvm-dwarfdump{_EXE}"
OBJDUMP = NDK_BIN / f"llvm-objdump{_EXE}"
PY = sys.executable


def run(cmd):
    r = subprocess.run([str(x) for x in cmd], capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        raise RuntimeError(f"Command failed ({r.returncode}): {cmd}\nSTDOUT:\n{r.stdout}\nSTDERR:\n{r.stderr}")
    return r.stdout


def check_elf_headers_and_loads(so_path: Path):
    raw = so_path.read_bytes()
    assert raw[:6] == b"\x7fELF\x02\x01", f"Not ELF64 LE: {so_path}"
    e_type, e_machine = struct.unpack_from("<HH", raw, 16)
    assert e_type == 3 and e_machine == 183, f"Expected ET_DYN AArch64, got {e_type}/{e_machine}"

    out = run([READELF, "-l", "-d", so_path])
    loads = []
    for ln in out.splitlines():
        m = re.match(r"\s*LOAD\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+([RWE ]+)\s+(0x[0-9a-f]+)", ln)
        if m:
            off, va, _pa, fsz, msz, _flg, al = m.groups()
            off_i, va_i, al_i = int(off, 16), int(va, 16), int(al, 16)
            assert al_i >= 0x4000, f"{so_path.name} PT_LOAD align < 16KB: {al}"
            assert (off_i % al_i) == (va_i % al_i), f"{so_path.name} misaligned off={off} va={va} align={al}"
            loads.append((off_i, va_i, int(fsz, 16), int(msz, 16), al_i))
    assert loads, f"No PT_LOAD segments in {so_path}"
    assert "TEXTREL" not in out, f"Forbidden TEXTREL in {so_path}!"
    return loads, out


def parse_rt_registered_syms():
    syms = set()
    rt_dir = ROOT / "src/android_rt"
    pat = re.compile(r'\bE\(\s*(?:CSTR\s+|STR\s+)?"([^"]+)"')
    for cpp in sorted(rt_dir.glob("*.cpp")):
        txt = cpp.read_text(encoding="utf-8")
        for m in re.finditer(r'\bE\(\s*(CSTR|STR)?\s*"([^"]+)"', txt):
            prefix, name = m.groups()
            if prefix == "STR":
                syms.add("__ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE" + name)
            elif prefix == "CSTR":
                syms.add("__ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE" + name)
            else:
                syms.add(name)
    return syms


def _scan_converted_file(path_str: str):
    import UnityPy
    env = UnityPy.load(path_str)
    top = env.file
    sfs = list(convert_ios_android._iter_serialized(top)) if top is not None else []
    shaders = 0
    metal_shaders = []
    non_gles3_shaders = []
    pvrtc_textures = []
    for sf in sfs:
        for o in sf.objects.values():
            tn = o.type.name
            if tn == "Shader":
                shaders += 1
                t = o.read_typetree()
                sname = t.get("m_ParsedForm", {}).get("m_Name", str(o.path_id))
                plats = t.get("platforms", [])
                if 14 in plats:
                    metal_shaders.append((path_str, sname, plats))
                if 9 not in plats:
                    non_gles3_shaders.append((path_str, sname, plats))
            elif tn == "Texture2D":
                t = o.read_typetree()
                fmt = t.get("m_TextureFormat")
                if fmt in (32, 33):
                    pvrtc_textures.append((path_str, t.get("m_Name", str(o.path_id)), fmt))
    return shaders, metal_shaders, non_gles3_shaders, pvrtc_textures


def check_apk_and_assets():
    import UnityPy
    from UnityPy.enums import BuildTarget

    bt, _android_jar, _clang, ext, exe = build_android_relink._android_tools()
    assert APK_PATH.is_file(), f"Missing built APK: {APK_PATH}"
    check_untrue_texts(ROOT / "work/ipa/Payload/ChuChu.app/Data/Raw/Language Strings", ASSETS_DIR / "Language Strings")

    # 10. APK 16KB alignment and v2+v3 signing
    run([bt / f"zipalign{exe}", "-c", "-P", "16", "4", APK_PATH])
    verify_out = run([bt / f"apksigner{ext}", "verify", "--verbose", APK_PATH])
    assert "Verified using v2 scheme (APK Signature Scheme v2): true" in verify_out, verify_out
    assert "Verified using v3 scheme (APK Signature Scheme v3): true" in verify_out, verify_out
    print(f"APK alignment & signing OK: {APK_PATH.name} ({APK_PATH.stat().st_size:,} bytes, 16KB aligned, v2+v3)")

    # 11. APK structure & 16KB ELF compliance on all 4 .so libraries
    required_stored_libs = [
        "lib/arm64-v8a/libmain.so",
        "lib/arm64-v8a/libunity.so",
        "lib/arm64-v8a/libil2cpp.so",
        "lib/arm64-v8a/libccr_android_rt.so",
    ]
    required_stored_assets = [
        "assets/bin/Data/globalgamemanagers",
        "assets/bin/Data/Managed/Metadata/global-metadata.dat",
        "assets/bin/Data/unity default resources",
        "assets/bin/Data/Resources/unity_builtin_extra",
        "assets/AssetBundles/ios/boot-3845275013",
    ]
    with zipfile.ZipFile(APK_PATH) as zf:
        infos = {zi.filename: zi for zi in zf.infolist()}
        assert "classes.dex" in infos, "Missing classes.dex in APK"
        for name in required_stored_libs + required_stored_assets:
            assert name in infos, f"Missing {name} in APK"
            assert infos[name].compress_type == zipfile.ZIP_STORED, f"{name} must be ZIP_STORED"
    loads_main, _ = check_elf_headers_and_loads(LIBMAIN)
    loads_unity, _ = check_elf_headers_and_loads(LIBUNITY)
    print(
        f"APK structure & ELF OK: classes.dex, 4 ZIP_STORED .so "
        f"(libmain {len(loads_main)} PT_LOAD, libunity {len(loads_unity)} PT_LOAD, align>=16KB), "
        f"{len(required_stored_assets)} key assets ZIP_STORED"
    )

    # 12. Converted assets audit (report, globalgamemanagers, metadata, 0 Metal shaders, 0 PVRTC textures)
    assert CONV_REPORT.is_file(), f"Missing conversion report: {CONV_REPORT}"
    crep = json.loads(CONV_REPORT.read_text(encoding="utf-8"))
    assert crep["files_failed"] == 0, crep
    # 308 converted iOS shaders + 6 native GLES3 shaders in replaced Android `unity default resources` = 314 total.
    assert crep["shaders_converted"] == 308, crep
    assert crep["pvrtc_converted"] == 99, crep
    assert crep["replaced_unity_default_resources"] is True, crep
    import macho_patch
    meta_p = ASSETS_DIR / "bin/Data/Managed/Metadata/global-metadata.dat"
    mb = meta_p.read_bytes()
    magic, ver, lit_off, lit_sz, str_off, str_sz = struct.unpack_from("<6I", mb, 0)
    assert magic == macho_patch.METADATA_MAGIC and ver == 27, (hex(magic), ver)
    lits = [
        mb[str_off + so : str_off + so + ln]
        for ln, so in (struct.unpack_from("<2I", mb, pos) for pos in range(lit_off, lit_off + lit_sz, 8))
        if so + ln <= str_sz
    ]
    assert b"http://127.0.0.1:27890" in lits, "Android global-metadata.dat missing plain-HTTP loopback gatekeeper"
    assert macho_patch.GATEKEEPER_URL not in lits, "Android global-metadata.dat still contains HTTPS gatekeeper"

    ggm_env = UnityPy.load(str(ASSETS_DIR / "bin/Data/globalgamemanagers"))
    ggm_sfs = list(convert_ios_android._iter_serialized(ggm_env.file))
    assert ggm_sfs and ggm_sfs[0].target_platform == BuildTarget.Android, ggm_sfs[0].target_platform if ggm_sfs else None
    found_bs = False
    for sf in ggm_sfs:
        for o in sf.objects.values():
            if o.type.name == "BuildSettings":
                t = o.read_typetree()
                assert t["m_GraphicsAPIs"] == [11], t["m_GraphicsAPIs"]
                found_bs = True
    assert found_bs, "Missing BuildSettings in converted globalgamemanagers"

    scan_files = [
        str(p)
        for p in sorted(ASSETS_DIR.rglob("*"))
        if p.is_file() and convert_ios_android._is_unity_data_file(p)
    ]
    total_sh = 0
    metal_all = []
    non_gles3_all = []
    pvrtc_all = []
    with ProcessPoolExecutor(max_workers=8) as ex:
        for sh, m_sh, ng_sh, pv in ex.map(_scan_converted_file, scan_files):
            total_sh += sh
            metal_all.extend(m_sh)
            non_gles3_all.extend(ng_sh)
            pvrtc_all.extend(pv)
    assert not metal_all, f"Metal shaders remaining: {metal_all[:5]}"
    assert not non_gles3_all, f"Shaders missing GLES3 (9): {non_gles3_all[:5]}"
    assert not pvrtc_all, f"PVRTC textures remaining: {pvrtc_all[:5]}"
    udr_sh, udr_m, udr_ng, udr_pv = _scan_converted_file(str(ASSETS_DIR / "bin/Data/unity default resources"))
    assert udr_sh == 6 and not udr_m and not udr_ng and not udr_pv, (udr_sh, udr_m, udr_ng, udr_pv)
    assert total_sh + udr_sh == 314, (total_sh, udr_sh)
    print(f"Converted assets audit OK: {len(scan_files)} data files, {total_sh} converted + {udr_sh} Android builtin = 314 shaders (0 Metal, all GLES3), 0 PVRTC")

    # 13. PVRTC -> ASTC_6x6 round-trip orientation, mip count & pixel fidelity on >=3 converted textures
    from PIL import Image
    checked_tex = []
    for p in sorted(IOS_DATA.rglob("*")):
        if len(checked_tex) >= 3:
            break
        if not p.is_file() or not convert_ios_android._is_unity_data_file(p):
            continue
        rel = p.relative_to(IOS_DATA)
        conv_p = (ASSETS_DIR / Path(*rel.parts[1:])) if rel.parts[0] == "Raw" else (ASSETS_DIR / "bin/Data" / rel)
        if not conv_p.is_file() or rel == Path("unity default resources"):
            continue
        src_env = UnityPy.load(str(p))
        src_objs = {}
        for sf in convert_ios_android._iter_serialized(src_env.file):
            for o in sf.objects.values():
                if o.type.name == "Texture2D":
                    t = o.read_typetree()
                    if t.get("m_TextureFormat") in (32, 33):
                        src_objs[(sf.name, o.path_id)] = (t.get("m_Name", str(o.path_id)), o, int(t.get("m_MipCount", 1)))
                        if len(src_objs) >= 3 - len(checked_tex):
                            break
            if len(src_objs) >= 3 - len(checked_tex):
                break
        if not src_objs:
            continue
        dst_env = UnityPy.load(str(conv_p))
        dst_objs = {}
        for sf in convert_ios_android._iter_serialized(dst_env.file):
            for o in sf.objects.values():
                if (sf.name, o.path_id) in src_objs:
                    dst_objs[(sf.name, o.path_id)] = o
        for key, (tname, so, src_mips) in src_objs.items():
            assert key in dst_objs, f"Missing converted texture {tname} ({key}) in {conv_p}"
            do = dst_objs[key]
            dt = do.read_typetree()
            assert dt.get("m_TextureFormat") == 50, f"{tname}: expected ASTC_6x6 (50), got {dt.get('m_TextureFormat')}"
            s_img = so.read().image.convert("RGBA")
            d_img = do.read().image.convert("RGBA")
            assert s_img.size == d_img.size, f"{tname}: size mismatch {s_img.size} vs {d_img.size}"
            if src_mips > 1:
                assert int(dt.get("m_MipCount", 1)) > 1, f"{tname}: expected mipmaps preserved"
            else:
                assert int(dt.get("m_MipCount", 1)) == 1, f"{tname}: unexpected mipmap count {dt.get('m_MipCount')}"
            sb = s_img.tobytes()
            db = d_img.tobytes()
            fb = s_img.transpose(Image.FLIP_TOP_BOTTOM).tobytes()
            mad_upright = sum(abs(a - b) for a, b in zip(sb, db)) / len(sb)
            mad_flipped = sum(abs(a - b) for a, b in zip(fb, db)) / len(fb)
            assert mad_upright < 12.0, f"{tname}: ASTC_6x6 mean abs diff too high: {mad_upright:.2f}"
            assert mad_upright < mad_flipped, f"{tname}: ASTC_6x6 looks Y-flipped ({mad_upright:.2f} >= {mad_flipped:.2f})"
            checked_tex.append(f"{tname} {s_img.size[0]}x{s_img.size[1]} mad={mad_upright:.2f}")
    assert len(checked_tex) >= 3, f"Expected >=3 PVRTC round-trip checks, got {checked_tex}"
    print(f"PVRTC->ASTC_6x6 parity OK ({len(checked_tex)} textures): {', '.join(checked_tex)}")

    # 14. Shader/rendering & mobile optimization checks (no vertex SSBO, no PostProcessing Y-flip, LDR/no-MSAA/FixedDpi)
    import blob2020
    checked_ps = 0
    checked_copy = 0
    for bundle_p in (
        ASSETS_DIR / "AssetBundles/ios/common/materials-2529357906",
        ASSETS_DIR / "AssetBundles/ios/game/common_scenes-3517423676",
        ASSETS_DIR / "AssetBundles/ios/ui/common-1021119188",
        ASSETS_DIR / "AssetBundles/ios/ui/gui_scenes-419592482",
    ):
        if not bundle_p.is_file():
            continue
        benv = UnityPy.load(str(bundle_p))
        for sf in convert_ios_android._iter_serialized(benv.file):
            for o in sf.objects.values():
                if o.type.name != "Shader":
                    continue
                st = o.read_typetree()
                sname = st.get("m_ParsedForm", {}).get("m_Name", "")
                if sname in ("Particles/Standard Unlit", "Particles/Standard Surface", "Hidden/PostProcessing/Copy") and st.get("compressedBlob"):
                    blobs = blob2020.parse_platform_blobs(
                        bytes(st["compressedBlob"]), st["offsets"][0], st["compressedLengths"][0], st["decompressedLengths"][0]
                    )
                    for bl in blobs:
                        code = bl["code"].decode("utf-8", "replace")
                        vs = code.split("#ifdef FRAGMENT", 1)[0]
                        if sname in ("Particles/Standard Unlit", "Particles/Standard Surface"):
                            assert "readonly buffer" not in vs, f"Vertex SSBO remained in {sname}"
                            checked_ps += 1
                        elif sname == "Hidden/PostProcessing/Copy":
                            assert "vec2(0.5, -0.5)" not in vs, f"Metal Y-flip remained in {sname}"
                            checked_copy += 1
    assert checked_ps > 0 and checked_copy > 0, (checked_ps, checked_copy)

    cam_checked = 0
    ppl_checked = 0
    for p in (
        ASSETS_DIR / "AssetBundles/ios/game/common_scenes-3517423676",
        ASSETS_DIR / "AssetBundles/ios/ui/gui_scenes-419592482",
    ):
        if not p.is_file():
            continue
        benv = UnityPy.load(str(p))
        for sf in convert_ios_android._iter_serialized(benv.file):
            for o in sf.objects.values():
                if o.type.name == "Camera":
                    ct = o.read_typetree()
                    assert ct.get("m_AllowMSAA") is False, f"Camera MSAA still enabled in {p.name}"
                    assert ct.get("m_HDR") is False, f"Camera HDR still enabled in {p.name}"
                    cam_checked += 1
                elif o.type.name == "MonoBehaviour":
                    try:
                        mt = o.read_typetree()
                    except Exception:
                        continue
                    if "finalBlitToCameraTarget" in mt:
                        assert mt.get("m_Enabled") == 0, f"PostProcessLayer still enabled in {p.name}"
                        ppl_checked += 1
    assert cam_checked > 0 and ppl_checked > 0, (cam_checked, ppl_checked)

    ps_checked = False
    for sf in ggm_sfs:
        for o in sf.objects.values():
            if o.type.name == "PlayerSettings":
                pt = o.read_typetree()
                assert pt.get("resolutionScalingMode") == 1, pt.get("resolutionScalingMode")
                assert pt.get("targetPixelDensity") == 160, pt.get("targetPixelDensity")
                ps_checked = True
    assert ps_checked, "Missing PlayerSettings in converted globalgamemanagers"
    print(
        f"Mobile perf & shader checks OK: 0 vertex SSBOs ({checked_ps} blobs), "
        f"0 PostProcessing Copy Y-flip ({checked_copy} blobs), "
        f"{cam_checked} Cameras (no MSAA/HDR), {ppl_checked} PostProcessLayers disabled, FixedDpi=160"
    )


def main():
    assert UF_PATH.is_file(), f"Missing iOS UnityFramework: {UF_PATH}"
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    # 1. Unity 2020.3.12f1 Android player check
    run([PY, ROOT / "tools/unity_android.py", "--check"])

    # 2. Relink iOS UnityFramework -> libil2cpp.so
    print(run([PY, ROOT / "tools/recomp_ios_android.py", UF_PATH, LIBIL2CPP, REPORT]).strip())

    # 3. Compile libccr_android_rt.so (includes embedded cross-platform multiplayer server)
    rt_srcs = build_android_relink.RT_SOURCES
    run([
        CLANGXX, "-std=c++20", "-shared", "-O2", "-fPIC", "-DCCR_STANDALONE_MP",
        "-Wl,-z,max-page-size=16384",
        "-Wl,-soname,libccr_android_rt.so",
        "-Wl,--export-dynamic",
        "-Wl,--no-undefined",
        "-static-libstdc++",
        *rt_srcs,
        "-llog", "-landroid", "-ldl", "-lm", "-lc",
        "-o", LIBRT,
    ])

    # 4. ELF64 AArch64, 16KB align, zero TEXTREL
    loads_il, _dyn_il = check_elf_headers_and_loads(LIBIL2CPP)
    loads_rt, _dyn_rt = check_elf_headers_and_loads(LIBRT)
    print(f"ELF checks OK: libil2cpp.so ({len(loads_il)} PT_LOAD, align=64KB), libccr_android_rt.so ({len(loads_rt)} PT_LOAD, align=16KB), 0 TEXTREL")

    # 5. libunity.so il2cpp_* export coverage (225/225)
    needed_il2cpp = sorted(set(m.decode() for m in re.findall(rb"\x00(il2cpp_[a-z0-9_]+)\x00", LIBUNITY.read_bytes())))
    il_exports = set()
    for ln in run([NM, "-D", "--defined-only", LIBIL2CPP]).splitlines():
        parts = ln.split()
        if len(parts) >= 3:
            il_exports.add(parts[2])
    missing_api = [s for s in needed_il2cpp if s not in il_exports]
    assert not missing_api, f"Missing il2cpp_* exports in libil2cpp.so: {missing_api}"
    assert "ccr_get_android_header" in il_exports
    print(f"il2cpp_* API coverage OK: {len(needed_il2cpp)}/{len(needed_il2cpp)} matched")

    # 6. libil2cpp.so R_AARCH64_GLOB_DAT imports satisfied by libccr_android_rt.so
    rt_exports = set()
    for ln in run([NM, "-D", "--defined-only", LIBRT]).splitlines():
        parts = ln.split()
        if len(parts) >= 3:
            rt_exports.add(parts[2])
    rel_out = run([READELF, "-r", LIBIL2CPP])
    glob_imports = re.findall(r"R_AARCH64_GLOB_DAT\s+[0-9a-f]+\s+(\S+)", rel_out)
    assert glob_imports, "No GLOB_DAT relocations found!"
    missing_rt = [s for s in glob_imports if s not in rt_exports]
    assert not missing_rt, f"Missing runtime exports in libccr_android_rt.so: {missing_rt}"
    assert "Java_com_unity3d_player_UnityPlayerActivity_nativeInitReUnited" in rt_exports, "Missing JNI multiplayer init export"
    print(f"GLOB_DAT imports & JNI OK: {len(glob_imports)}/{len(glob_imports)} exported by libccr_android_rt.so")

    # 7. Reachable non-plugin Mach-O stubs coverage
    report = json.loads(REPORT.read_text(encoding="utf-8"))
    rt_syms = parse_rt_registered_syms()
    stubs_reach = report["reachable_audit"]["stubs_reachable"]
    missing_stubs = [s for s in stubs_reach if s not in rt_syms]
    assert not missing_stubs, f"Missing reachable non-plugin Mach-O stubs in src/android_rt/: {missing_stubs}"
    print(f"Reachable Mach-O stubs OK: {len(stubs_reach)}/{len(stubs_reach)} covered in src/android_rt/")

    # 8. DWARF .eh_frame verification (0 errors/warnings + Mode-3 advance_loc check)
    dw = subprocess.run([str(DWARFDUMP), "--eh-frame", str(LIBIL2CPP)], capture_output=True, text=True, errors="replace")
    assert dw.returncode == 0, f"llvm-dwarfdump failed: {dw.stderr[:400]}"
    bad_lines = [ln for ln in dw.stdout.splitlines() if re.search(r"error:|warning:|invalid|unknown|corrupt", ln, re.I)]
    assert not bad_lines, f"DWARF errors: {bad_lines[:10]}"
    cie_count = sum(1 for ln in dw.stdout.splitlines() if ln.endswith(" CIE"))
    fde_count = sum(1 for ln in dw.stdout.splitlines() if " FDE cie=" in ln)
    assert cie_count == 2, f"Expected 2 CIEs, got {cie_count}"
    assert fde_count == report["eh_frame_stats"]["total_fdes"], (fde_count, report["eh_frame_stats"]["total_fdes"])
    # Check Mode-3 FDE 0x2e808 has byte-exact advance_loc (4 bytes, NOT 16!)
    idx = dw.stdout.find("pc=0002e808...0002e814")
    assert idx >= 0, "Missing Mode-3 FDE for 0x2e808!"
    snippet = dw.stdout[idx : idx + 250]
    assert "advance_loc: 4 to 0x2e80c" in snippet, f"Bad Mode-3 advance_loc:\n{snippet}"
    print(f".eh_frame OK: {cie_count} CIEs, {fde_count} FDEs ({report['eh_frame_stats']['lsda']} LSDA), 0 errors, Mode-3 exact")

    # 9. Verify all 87 ARM64 branch patches (4 op + 83 plugin/objc/game hooks) decode to b 0x227...
    ccr_text_va = int(report["segments"]["ccr_text_va"], 16)
    all_patches = [int(x, 16) for x in report["op_patches"]] + [int(p["va"], 16) for p in report["plugin_patches"]]
    for va in all_patches:
        dis = run([OBJDUMP, "-d", f"--start-address={hex(va)}", f"--stop-address={hex(va + 4)}", LIBIL2CPP])
        m = re.search(r"\tb\t(0x[0-9a-f]+)", dis)
        assert m, f"Patch at {hex(va)} is not an unconditional B:\n{dis}"
        tgt = int(m.group(1), 16)
        assert ccr_text_va <= tgt < ccr_text_va + 0x10000, f"Patch target out of .ccr_text: {hex(va)} -> {hex(tgt)}"
    print(f"Branch patches OK: {len(all_patches)}/{len(all_patches)} decode to valid B -> .ccr_text")

    for va, _old, new in recomp_ios_android.CODE_EDITS:
        dis = run([OBJDUMP, "-d", f"--start-address={hex(va)}", f"--stop-address={hex(va + 4)}", LIBIL2CPP])
        assert f"{new:08x}" in dis, f"Code edit at {hex(va)} is missing:\n{dis}"

    # 10-13. Stage 2B APK & converted assets verification
    check_apk_and_assets()

    print("STAGE 2A/2B HOST VERIFICATION PASSED")


if __name__ == "__main__":
    main()
