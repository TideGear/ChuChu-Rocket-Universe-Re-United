"""Zero-game-file host verification for Mach-O patching, CI binary bundling, IPA packing, and ci.yml.

Does NOT require Original Game Files/ or work/. Suitable for GitHub Actions CI on all OSes.
"""
from pathlib import Path
import plistlib
import re
import struct
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import macho_patch
import patch_macos
import patch_ios

LAN_URL = "http://127.0.0.1:27890"


def _make_macho_64(cputype: int, filetype: int, with_codesig: bool = False) -> bytes:
    """Build a minimal valid 64-bit LE Mach-O with LC_SEGMENT_64 and optional LC_CODE_SIGNATURE."""
    cmds = bytearray()
    ncmds = 0

    # LC_SEGMENT_64 (72 bytes) + 1 section_64 (80 bytes) = 152 bytes; section file offset at 0x1000 (4096)
    seg = bytearray(72 + 80)
    struct.pack_into("<2I", seg, 0, macho_patch.LC_SEGMENT_64, len(seg))
    seg[8:14] = b"__TEXT"
    struct.pack_into("<4Q4I", seg, 24, 0, 0x2000, 0, 0x2000, 5, 5, 1, 0)
    seg[72:78] = b"__text"
    seg[88:94] = b"__TEXT"
    struct.pack_into("<2Q2I", seg, 72 + 32, 0x1000, 0x10, 0x1000, 2)
    cmds.extend(seg)
    ncmds += 1

    if with_codesig:
        cs = struct.pack("<4I", macho_patch.LC_CODE_SIGNATURE, 16, 0x1100, 0x100)
        cmds.extend(cs)
        ncmds += 1

    hdr = struct.pack("<8I", macho_patch.MH_MAGIC_64, cputype, 0, filetype, ncmds, len(cmds), 0, 0)
    out = bytearray(0x2000)
    out[:32] = hdr
    out[32 : 32 + len(cmds)] = cmds
    return bytes(out)


def _make_metadata(version: int) -> bytes:
    """Build a minimal synthetic IL2CPP global-metadata.dat (v24 or v27) with the gatekeeper literal."""
    str_blob = b"hello" + macho_patch.GATEKEEPER_URL + b"world"
    lit_entries = struct.pack(
        "<4I",
        5, 0,
        len(macho_patch.GATEKEEPER_URL), 5,
    )
    lit_off = 24
    str_off = lit_off + len(lit_entries)
    hdr = struct.pack(
        "<6I",
        macho_patch.METADATA_MAGIC,
        version,
        lit_off, len(lit_entries),
        str_off, len(str_blob),
    )
    return hdr + lit_entries + str_blob


def _read_literals(meta_path: Path) -> tuple[int, list[bytes]]:
    b = meta_path.read_bytes()
    magic, ver, lit_off, lit_sz, str_off, str_sz = struct.unpack_from("<6I", b, 0)
    assert magic == macho_patch.METADATA_MAGIC
    out = []
    pos = lit_off
    while pos + 8 <= lit_off + lit_sz:
        ln, so = struct.unpack_from("<2I", b, pos)
        out.append(b[str_off + so : str_off + so + ln])
        pos += 8
    return ver, out


def _write_plist(path: Path, extra: dict | None = None) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    d = {"CFBundleIdentifier": "com.example.test", "CFBundleShortVersionString": "1.0"}
    if extra:
        d.update(extra)
    path.write_bytes(plistlib.dumps(d, fmt=plistlib.FMT_XML))


def test_macho_and_metadata_helpers():
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)

        # Mach-O strip LC_CODE_SIGNATURE + inject LC_LOAD_DYLIB + idempotency
        exe = t / "test_bin"
        exe.write_bytes(_make_macho_64(patch_macos.CPU_TYPE_X86_64, 2, with_codesig=True))
        r1 = macho_patch.inject_load_dylib(exe, patch_macos.MAC_DYLIB_INSTALL, strip_codesig=True)
        assert r1["stripped_codesig"] is True and r1["already_present"] is False
        mi = macho_patch.inspect_macho_64(exe.read_bytes())
        assert not mi["has_codesig"]
        assert mi["free_hdr_pad"] >= 0
        assert any(c == macho_patch.LC_LOAD_DYLIB and n == patch_macos.MAC_DYLIB_INSTALL for c, n in mi["dylibs"])
        r2 = macho_patch.inject_load_dylib(exe, patch_macos.MAC_DYLIB_INSTALL, strip_codesig=True)
        assert r2["already_present"] is True and r2["stripped_codesig"] is False

        # Metadata v24 & v27 + idempotency + >37 byte rejection
        for ver in (24, 27):
            mp = t / f"meta_{ver}.dat"
            mp.write_bytes(_make_metadata(ver))
            m1 = macho_patch.patch_metadata_gatekeeper(mp, LAN_URL)
            assert m1["version"] == ver and m1["already_patched"] is False
            got_ver, lits = _read_literals(mp)
            assert got_ver == ver and LAN_URL.encode() in lits and macho_patch.GATEKEEPER_URL not in lits
            m2 = macho_patch.patch_metadata_gatekeeper(mp, LAN_URL)
            assert m2["already_patched"] is True
            try:
                macho_patch.patch_metadata_gatekeeper(mp, "http://this-hostname-is-way-too-long.example.com:27890")
                raise AssertionError("Expected ValueError for >37-byte URL")
            except ValueError:
                pass

        # ATS plist helper
        pl = t / "Info.plist"
        _write_plist(pl)
        macho_patch.enable_lan_ats(pl)
        assert plistlib.loads(pl.read_bytes())["NSAppTransportSecurity"]["NSAllowsArbitraryLoads"] is True
    print("macho_patch helpers OK (x86_64/v24/v27/ATS/idempotency/bounds)")


def test_patch_macos_with_ci_dylib():
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        src = t / "Orig.app"
        for rel in (patch_macos.MAC_BIN_REL, patch_macos.MAC_GA_REL):
            p = src / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(_make_macho_64(patch_macos.CPU_TYPE_X86_64, 2 if rel == patch_macos.MAC_BIN_REL else 6, with_codesig=True))
        _write_plist(src / patch_macos.MAC_PLIST_REL)
        mp = src / patch_macos.MAC_META_REL
        mp.parent.mkdir(parents=True, exist_ok=True)
        mp.write_bytes(_make_metadata(24))

        good_dylib = t / "libReUnitedMac.dylib"
        good_dylib.write_bytes(_make_macho_64(patch_macos.CPU_TYPE_X86_64, 6))
        bad_dylib = t / "wrong_arch.dylib"
        bad_dylib.write_bytes(_make_macho_64(patch_ios.CPU_TYPE_ARM64, 6))

        staged = t / "out/ReUnited.app"
        rep = patch_macos.patch_macos(src, out_app=staged, lan_host=LAN_URL, dylib_path=good_dylib)
        assert rep["dylib_bundled"] is True
        assert (staged / "Contents/Frameworks/libReUnitedMac.dylib").read_bytes() == good_dylib.read_bytes()
        assert (t / "out/patch_report.json").is_file()

        try:
            patch_macos.patch_macos(src, out_app=t / "out2/Bad.app", lan_host=LAN_URL, dylib_path=bad_dylib)
            raise AssertionError("Expected ValueError for wrong-arch macOS dylib")
        except ValueError:
            pass
    print("patch_macos CI dylib bundling & arch check OK")


def test_patch_ios_with_ci_framework_and_ipa():
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        src = t / "Orig.app"
        uf = src / patch_ios.IOS_UF_REL
        uf.parent.mkdir(parents=True, exist_ok=True)
        uf.write_bytes(_make_macho_64(patch_ios.CPU_TYPE_ARM64, 6, with_codesig=True))
        _write_plist(src / patch_ios.IOS_PLIST_REL)
        mp = src / patch_ios.IOS_META_REL
        mp.parent.mkdir(parents=True, exist_ok=True)
        mp.write_bytes(_make_metadata(27))

        ci_fw = t / "ReUnitediOS.framework"
        ci_fw.mkdir()
        good_fw_bin = ci_fw / "ReUnitediOS"
        good_fw_bin.write_bytes(_make_macho_64(patch_ios.CPU_TYPE_ARM64, 6))
        (ci_fw / "Info.plist").write_bytes((ROOT / "src/ios/Info.plist").read_bytes())

        bad_fw = t / "bad_x64.dylib"
        bad_fw.write_bytes(_make_macho_64(patch_macos.CPU_TYPE_X86_64, 6))

        out_dir = t / "ios_out"
        ipa_path = out_dir / "Test-Unsigned.ipa"
        rep = patch_ios.patch_ios(
            src,
            out_dir=out_dir,
            lan_host=LAN_URL,
            allow_unknown=True,
            framework_path=ci_fw,
            pack_ipa=ipa_path,
        )
        assert rep["framework_bundled"] is True
        assert ipa_path.is_file()
        with zipfile.ZipFile(ipa_path) as zf:
            names = set(zf.namelist())
            assert "Payload/ChuChu.app/Frameworks/ReUnitediOS.framework/ReUnitediOS" in names
            assert "Payload/ChuChu.app/Frameworks/ReUnitediOS.framework/Info.plist" in names
            assert zf.read("Payload/ChuChu.app/Frameworks/ReUnitediOS.framework/ReUnitediOS") == good_fw_bin.read_bytes()
            assert zf.testzip() is None

        try:
            patch_ios.patch_ios(src, out_dir=t / "ios_bad", allow_unknown=True, framework_path=bad_fw)
            raise AssertionError("Expected ValueError for wrong-arch iOS framework")
        except ValueError:
            pass
    print("patch_ios CI framework bundling, arch check & IPA packing OK")


def test_ci_workflow():
    wf = ROOT / ".github/workflows/ci.yml"
    assert wf.is_file(), f"Missing workflow: {wf}"
    text = wf.read_text(encoding="utf-8")
    assert "\t" not in text, "ci.yml must not contain tab characters"
    for job in ("  apple:", "  android:", "  windows:", "  linux-checks:"):
        assert job in text, f"Missing CI job: {job}"
    for forbidden in ("Original Game Files", ".dmg", "UnityFramework", "GameAssembly.dylib", "global-metadata.dat"):
        assert forbidden not in text, f"Forbidden game reference in ci.yml: {forbidden}"
    try:
        import yaml
        doc = yaml.safe_load(text)
        assert set(doc["jobs"].keys()) == {"apple", "android", "windows", "linux-checks", "android-builder"}
    except ImportError:
        pass
    print(".github/workflows/ci.yml structure & safety OK")


def test_package_is_complete():
    """Every project file that a packaged source includes must be packaged too."""
    import re
    from launcher import BUILD_FILES
    for name in BUILD_FILES:
        if not name.startswith("src/"):
            continue
        for inc in re.findall(r'^#include "([^"]+)"', (ROOT / name).read_text(encoding="utf-8"), re.M):
            path = "src/" + inc
            if inc.startswith(("android_rt/", "../gen/")) or not (ROOT / path).is_file():
                continue    # not used on Windows, or generated during the build
            assert path in BUILD_FILES, f"{name} includes {path}, which tools/launcher.py does not package"
    print("Windows package includes every header OK")


def test_apple_sources():
    """The three places that compile the Apple libraries must agree."""
    import re
    ci = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
    for script, main_src in (("src/macos/build_macos.sh", "src/macos/reunited_mac.cpp"), ("src/ios/build_ios.sh", "src/ios/reunited_ios.cpp")):
        local = {"src/" + p for p in re.findall(r'"\$\{SCRIPT_DIR\}/\.\./(\S+\.cpp)"', (ROOT / script).read_text(encoding="utf-8"))}
        step = ci[ci.index(main_src):]
        step = set(re.findall(r"src/\S+\.cpp", step[: step.index(" -o ")])) - {main_src}
        assert local == step and local, f"{script} and ci.yml compile different files: {local ^ step}"
        assert all((ROOT / p).is_file() for p in local)
    print("Apple source lists agree OK")


def main():
    test_macho_and_metadata_helpers()
    test_patch_macos_with_ci_dylib()
    test_patch_ios_with_ci_framework_and_ipa()
    test_ci_workflow()
    test_package_is_complete()
    test_apple_sources()
    print("ZERO-GAME-FILE CI HOST TESTS PASSED")


if __name__ == "__main__":
    main()
