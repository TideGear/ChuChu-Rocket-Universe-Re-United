"""Host-only verification for Stage 3 native macOS/iOS patchers and unified tools/build.py --check."""
import hashlib
import json
from pathlib import Path
import plistlib
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import macho_patch
import patch_macos
import patch_ios

PY = sys.executable
MAC_APP = ROOT / "work/dmg/Chu Chu Rocket Universe.app"
IOS_APP = ROOT / "work/ipa/Payload/ChuChu.app"
IOS_IPA = next((ROOT / "Original Game Files").glob("*.ipa"), None)
LAN_URL = "http://127.0.0.1:27890"


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _literal_strings(meta_path: Path) -> tuple[int, list[bytes]]:
    b = meta_path.read_bytes()
    magic, ver, lit_off, lit_sz, str_off, str_sz = struct.unpack_from("<6I", b, 0)
    assert magic == macho_patch.METADATA_MAGIC
    out = []
    pos = lit_off
    while pos + 8 <= lit_off + lit_sz:
        ln, so = struct.unpack_from("<2I", b, pos)
        if so + ln <= str_sz:
            out.append(b[str_off + so : str_off + so + ln])
        pos += 8
    return ver, out


def test_macos_patcher():
    assert MAC_APP.is_dir(), f"Missing extracted Mac app: {MAC_APP}"
    orig_files = [
        MAC_APP / patch_macos.MAC_BIN_REL,
        MAC_APP / patch_macos.MAC_PLIST_REL,
        MAC_APP / patch_macos.MAC_META_REL,
    ]
    before = {p: _sha256(p) for p in orig_files}

    rep = patch_macos.patch_macos(MAC_APP, lan_host=LAN_URL, inject_dylib=True)
    staged = Path(rep["staged_app"])

    # Originals untouched
    for p, digest in before.items():
        assert _sha256(p) == digest, f"Original Mac file modified: {p}"

    # Mach-O check
    bin_path = staged / patch_macos.MAC_BIN_REL
    mi = macho_patch.inspect_macho_64(bin_path.read_bytes())
    assert not mi["has_codesig"], "LC_CODE_SIGNATURE should be stripped"
    assert mi["free_hdr_pad"] >= 0 and 32 + mi["sizeofcmds"] <= mi["min_sect_off"]
    assert any(cmd == macho_patch.LC_LOAD_DYLIB and nm == patch_macos.MAC_DYLIB_INSTALL for cmd, nm in mi["dylibs"])

    # Metadata check
    meta_path = staged / patch_macos.MAC_META_REL
    ver, lits = _literal_strings(meta_path)
    assert ver == 24
    assert LAN_URL.encode() in lits
    assert macho_patch.GATEKEEPER_URL not in lits

    # ATS check
    info = plistlib.loads((staged / patch_macos.MAC_PLIST_REL).read_bytes())
    assert info["NSAppTransportSecurity"]["NSAllowsArbitraryLoads"] is True

    # Idempotency check
    d2 = macho_patch.inject_load_dylib(bin_path, patch_macos.MAC_DYLIB_INSTALL, strip_codesig=True)
    m2 = macho_patch.patch_metadata_gatekeeper(meta_path, LAN_URL)
    assert d2["already_present"] is True and d2["stripped_codesig"] is False
    assert m2["already_patched"] is True
    print(f"macOS patcher OK: {staged.name}, ncmds={mi['ncmds']}, pad={mi['free_hdr_pad']}B, meta v{ver}, idempotent")


def test_ios_patcher():
    assert IOS_APP.is_dir(), f"Missing extracted iOS app: {IOS_APP}"
    orig_files = [
        IOS_APP / patch_ios.IOS_UF_REL,
        IOS_APP / patch_ios.IOS_PLIST_REL,
        IOS_APP / patch_ios.IOS_META_REL,
    ]
    before = {p: _sha256(p) for p in orig_files}

    rep = patch_ios.patch_ios(IOS_APP, lan_host=LAN_URL, inject_dylib=True)
    staged = Path(rep["staged_app"])

    # Originals untouched
    for p, digest in before.items():
        assert _sha256(p) == digest, f"Original iOS file modified: {p}"

    # Mach-O check
    uf_path = staged / patch_ios.IOS_UF_REL
    mi = macho_patch.inspect_macho_64(uf_path.read_bytes())
    assert not mi["has_codesig"], "LC_CODE_SIGNATURE should be stripped"
    assert mi["free_hdr_pad"] >= 0 and 32 + mi["sizeofcmds"] <= mi["min_sect_off"]
    assert any(cmd == macho_patch.LC_LOAD_DYLIB and nm == patch_ios.IOS_FW_INSTALL for cmd, nm in mi["dylibs"])

    # Framework Info.plist check
    fw_plist = staged / "Frameworks/ReUnitediOS.framework/Info.plist"
    assert fw_plist.is_file()
    fw_info = plistlib.loads(fw_plist.read_bytes())
    assert fw_info["CFBundleExecutable"] == "ReUnitediOS" and fw_info["CFBundlePackageType"] == "FMWK"

    # Metadata check
    meta_path = staged / patch_ios.IOS_META_REL
    ver, lits = _literal_strings(meta_path)
    assert ver == 27
    assert LAN_URL.encode() in lits
    assert macho_patch.GATEKEEPER_URL not in lits

    # ATS check
    info = plistlib.loads((staged / patch_ios.IOS_PLIST_REL).read_bytes())
    assert info["NSAppTransportSecurity"]["NSAllowsArbitraryLoads"] is True

    # Idempotency check
    d2 = macho_patch.inject_load_dylib(uf_path, patch_ios.IOS_FW_INSTALL, strip_codesig=True)
    m2 = macho_patch.patch_metadata_gatekeeper(meta_path, LAN_URL)
    assert d2["already_present"] is True and d2["stripped_codesig"] is False
    assert m2["already_patched"] is True
    print(f"iOS patcher OK: {staged.name}, ncmds={mi['ncmds']}, pad={mi['free_hdr_pad']}B, meta v{ver}, idempotent")


def test_build_checks():
    assert IOS_IPA is not None and IOS_IPA.is_file(), "Missing iOS .ipa under Original Game Files/"
    cases = [
        ("windows", MAC_APP, "windows", "supported"),
        ("macos", MAC_APP, "macos", "supported"),
        ("linux", MAC_APP, "linux", "supported (Wine/Proton + DXVK via Windows x64 build)"),
        ("android", IOS_IPA, "android_relink", "supported"),
        ("ios", IOS_IPA, "ios", "supported"),
    ]
    for target, src, key, expected in cases:
        r = subprocess.run([PY, str(ROOT / "tools/build.py"), target, str(src), "--check"], capture_output=True, text=True)
        assert r.returncode == 0, f"build.py {target} --check failed ({r.returncode}):\nSTDOUT: {r.stdout}\nSTDERR: {r.stderr}"
        data = json.loads(r.stdout)
        assert data[key] == expected, (target, key, data[key], expected)
    print("tools/build.py --check OK: all 5 targets (windows, macos, linux, android, ios)")


def main():
    test_macos_patcher()
    test_ios_patcher()
    test_build_checks()
    print("STAGE 3 NATIVE PATCHER VERIFICATION PASSED")


if __name__ == "__main__":
    main()
