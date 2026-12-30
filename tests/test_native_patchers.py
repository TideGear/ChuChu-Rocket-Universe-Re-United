"""Host-only verification for Stage 3 native macOS/iOS patchers and unified tools/build.py --check."""
import hashlib
import json
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import apple_hooks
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


def check_untrue_texts(original: Path, staged: Path):
    """The iCloud message is blank in every language, and nothing else in the text files changed."""
    files = sorted(original.glob("*.bytes"))
    assert files
    blanked = 0
    for f in files:
        old, new = f.read_bytes(), (staged / f.name).read_bytes()
        assert len(old) == len(new), f.name
        diff = [i for i, (a, b) in enumerate(zip(old, new)) if a != b]
        if b"BODY_SAVEGAME_ICLOUD_TIP" not in old:
            assert not diff, f.name
            continue
        at = old.index(b"BODY_SAVEGAME_ICLOUD_TIP") + 24
        assert diff and at < diff[0] and diff[-1] < at + 1000 and all(new[i] == 0x20 for i in diff), f.name
        assert b"iCloud" in old[at : diff[-1] + 1] and b"iCloud" not in new, f.name
        blanked += 1
    assert blanked, "no language has the message"
    print(f"Untrue messages OK: blank in {blanked} of {len(files)} text files")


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


def _runtime_table(arm: bool) -> tuple[int, list[int], list[int]]:
    """kTable, the kHooked places and the kPointers slots of src/apple/rt_apple.cpp."""
    text = (ROOT / "src/apple/rt_apple.cpp").read_text(encoding="utf-8")
    text = text[text.index("#define H(at, fn)"):]
    ios, mac = text[: text.index("#else")], text[text.index("#else") : text.index("#undef H")]
    part = ios if arm else mac
    split = part.index("kPointers[]")
    nums = lambda t: [int(x, 16) for x in re.findall(r"\bH\((0x[0-9A-F]+),", t)]
    return int(re.search(r"kTable = (0x[0-9A-F]+)", part)[1], 16), nums(part[part.index("kHooked[]"):split]), nums(part[split:])


def test_apple_hooks():
    """Follow every branch the patcher writes: site -> stub -> slot, and the way back to the original code."""
    import capstone
    from machlib import Image
    for game, staged, orig, arm in (
        (apple_hooks.IOS, ROOT / "work/ios/Payload/ChuChu.app" / patch_ios.IOS_UF_REL, IOS_APP / patch_ios.IOS_UF_REL, True),
        (apple_hooks.MAC, ROOT / "work/macos/Chu Chu Rocket Universe Re-United.app" / patch_macos.MAC_GA_REL, MAC_APP / patch_macos.MAC_GA_REL, False),
    ):
        new, old = staged.read_bytes(), orig.read_bytes()
        lo, hi = game["cave"]
        kinds = dict(game["hooks"])
        table, hooked, pointers = _runtime_table(arm)
        assert table == lo and sorted(hooked) == sorted(kinds), "rt_apple.cpp and apple_hooks.py list different places"
        assert new[lo : lo + 16] == apple_hooks.MAGIC and struct.unpack_from("<I", new, lo + 16)[0] == len(kinds)

        # The slots must be zero-filled memory that no section uses, and the pointer slots must be in zero-filled sections.
        img = Image(str(orig))
        for i in range(len(kinds)):
            slot = struct.unpack_from("<2I", new, lo + 24 + 8 * i)[1]
            assert not any(s.va <= slot < s.va + s.size for s in img.secs) and any(s.va + s.fs <= slot and slot + 8 <= s.va + s.vs for s in img.segs)
        for p in pointers:
            assert p % 8 == 0 and any(s.va <= p < s.va + s.size and s.flags & 0xFF == 1 for s in img.secs), hex(p)

        cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM) if arm else capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        at = lambda data, va, n=1: [f"{i.mnemonic} {i.op_str}".strip() for i in cs.disasm(data[va : va + 16 * n], va, n)]
        for i in range(len(kinds)):
            site, slot = struct.unpack_from("<2I", new, lo + 24 + 8 * i)
            branch = at(new, site)[0].split()
            stub = int(branch[1].lstrip("#"), 16)
            assert lo < stub < hi
            code = at(new, stub, 6)
            if arm:
                assert code[:4] == [f"adrp x16, #{slot & ~0xFFF:#x}", f"ldr x16, [x16, #{slot & 0xFFF:#x}]", f"cbz x16, #{stub + 16:#x}", "br x16"], code
                if kinds[site] == "call":
                    assert code[4] == at(old, site)[0].replace("bl ", "b ")
                else:
                    assert code[4] == at(old, site)[0] and code[5] == f"b #{site + 4:#x}", code
            else:
                assert code == [f"mov r11, qword ptr [rip + {slot - stub - 7:#x}]", "test r11, r11", f"je {stub + 15:#x}", "jmp r11", at(old, site)[0]] + code[5:], code
        # Nothing else changed after the load commands.
        edits = [(p, bytes.fromhex(a), bytes.fromhex(b)) for p, a, b in game["edits"]]
        assert all(old[p : p + len(a)] == a and new[p : p + len(b)] == b for p, a, b in edits)
        # The "Use of Data" edit jumps to the code that reports access as granted.
        assert at(new, edits[0][0]) == (["b #0xdcc874"] if arm else ["jmp 0x334bbf"])
        allowed = set(range(lo, hi)) | {s + k for s in kinds for k in range(5)} | {p + k for p, a, _ in edits for k in range(len(a))}
        cmds = 32 + max(struct.unpack_from("<I", d, 20)[0] for d in (new, old))
        a, b = memoryview(new), memoryview(old)
        step = 1 << 16
        diff = [k for o in range(0, len(old), step) if a[o : o + step] != b[o : o + step] for k in range(o, min(o + step, len(old))) if a[k] != b[k]]
        assert len(new) == len(old) and all(k in allowed or k < cmds for k in diff)
        assert apple_hooks.install(staged, game, game["sha256"]) == {"installed": True, "hooks": len(kinds)}
        print(f"Apple hooks OK: {staged.name}, {len(kinds)} branches, {len(pointers)} pointers")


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
    check_untrue_texts(IOS_APP / "Data/Raw/Language Strings", ROOT / "work/ios/Payload/ChuChu.app/Data/Raw/Language Strings")
    test_apple_hooks()
    test_build_checks()
    print("STAGE 3 NATIVE PATCHER VERIFICATION PASSED")


if __name__ == "__main__":
    main()
