"""Static relinker: iOS 1.3.0 ARM64 Mach-O UnityFramework -> Android ARM64 ELF libil2cpp.so.

Preserves DELTA = 0 so every PC-relative instruction inside __text, il2cpp, __DATA_CONST, and __DATA
keeps its exact Mach-O virtual address. Zero text relocations (all external slots sit in writable
PT_LOAD segments). Converts ARM64 __unwind_info (+ 13 __eh_frame FDEs) to PC-relative DWARF .eh_frame
and .eh_frame_hdr.
"""
import bisect
from collections import deque
import hashlib
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from machlib import Image

TESTED_UF_SHA256 = "a9ad903fffd248e17c7e4c9648b89a95425f9b4bd7bd83624a8d7eca88d3665f"
PAGE_ALIGN = 0x10000  # 64 KB alignment (exceeds Android 16 KB page-size requirement)

# Fixed address ranges for tested iOS 1.3.0 UnityFramework
TEXT_END = 0x1D18000
DATA_CONST_VA = 0x1D18000
DATA_CONST_END = 0x1E00000
DATA_VA = 0x1E00000
DATA_FILE_END = 0x1F2C000
DATA_MEM_END = 0x2270000

LIBIL2CPP_LO = 0xB50000
LIBIL2CPP_HI = 0xCAF000
LIBIL2CPP_INIT_LO = 0xB35000
LIBIL2CPP_INIT_HI = 0xD00000
PLUGIN_LO = 0xD12CF8
PLUGIN_HI = 0xD1B000

# 4 Unity allocator operator new/delete stubs patched to malloc/free
OP_PATCHES = [
    (0x1EF69C, "op_new", 0xA9BE4FF4),
    (0x1EF96C, "op_new", 0xA9BE4FF4),
    (0x1EF9C4, "op_delete", 0xA9BE4FF4),
    (0x1EFC00, "op_delete", 0xA9BE4FF4),
]

# 19 direct _objc_* callers inside il2cpp section
OBJC_DIRECT_PATCHES = [
    (0xD30A04, "HLNativeShare$$HLNativeShare_Share"),
    (0x13F0F20, "Hardlight.HLNotificationsNativeBridge$$Initialise"),
    (0x13F213C, "Hardlight.HLNotificationsNativeBridge$$Unity_NotificationsInitialise"),
    (0x13FE56C, "HLCloud.Plugin.Cloud_iOS$$HLCloud_RetrieveAllCloudKeys"),
    (0x13FE604, "HLCloud.Plugin.Cloud_iOS$$HLCloud_StringForKey"),
    (0x13FE69C, "HLCloud.Plugin.Cloud_iOS$$HLCloud_SetStringForKey"),
    (0x1410CF0, "Hardlight.HLHealthMonitor$$HLStopHealthMonitoring"),
    (0x1410D40, "Hardlight.HLHealthMonitor$$Stop"),
    (0x141A074, "Hardlight.HLOutputPluginIOSAndTvOS$$Unity_TestNativeLogError"),
    (0x141A098, "Hardlight.HLOutputPluginIOSAndTvOS$$InternalTestNativeLogError"),
    (0x141FAC8, "Hardlight.HLUnityCore$$GetScreenUnusableHeaderHeightInPixels"),
    (0x141FB2C, "Hardlight.HLUnityCoreNativeBridge$$GetScreenUnusableHeaderHeightInPixels"),
    (0x141FB40, "Hardlight.HLUnityCore$$GetScreenUnusableFooterHeightInPixels"),
    (0x141FBA4, "Hardlight.HLUnityCoreNativeBridge$$GetScreenUnusableFooterHeightInPixels"),
    (0x14210D0, "Hardlight.HLUnityCoreNativeBridge$$Unity_GetScreenUnusableHeaderHeightInPixels"),
    (0x14210E4, "Hardlight.HLUnityCoreNativeBridge$$Unity_GetScreenUnusableFooterHeightInPixels"),
    (0x1586744, "Unity.Notifications.iOS.iOSNotificationsWrapper$$NSDictionaryToCs"),
    (0x1587674, "Unity.Notifications.iOS.iOSNotificationsWrapper$$_RemoveDeliveredNotification"),
    (0x15877D0, "Unity.Notifications.iOS.iOSNotificationsWrapper$$_ReadNSDictionary"),
]

# Extra game-logic patch sites (FairPlay register already no-op on Mac; make explicit no-op on Android)
GAME_PATCHES = [
    (0xE096C4, "FPBundleIntegration$$Register"),
    # Tail call to SetState: Back from the Achievements page returns to the first Settings screen (ccr_settings_back).
    (0xD776C4, "Hardlight.UI.SettingsPage$$Action_OnBack+0xd8"),
    # The Game Center button on the title and pause screens stays hidden (ccr_hide_game_center).
    (0xE0DEF8, "GameCenterAccessPointWrapper$$Awake"),
    # Tail call to MetagameManager.StoreGameResult: a finished cut level is not part of the story (ccr_store_result).
    (0xE38970, "GameRuntimeManager$$OnGameResult+0x7c"),
]

# (place, original instruction, new instruction). SEGA's "Use of Data" page asks about a service that is gone, so Multiplayer opens without it:
# LegalPlugin.RunLegalFlowCoroutine goes straight to "access granted". tools/apple_hooks.py has the same edit.
CODE_EDITS = [(0xDCC7B0, 0xD0008555, 0x14000031)]

# Wrapped il2cpp_* exports forwarded through .ccr_got -> libccr_android_rt.so
WRAPPED_IL2CPP = [
    "il2cpp_init",
    "il2cpp_set_data_dir",
    "il2cpp_add_internal_call",
    "il2cpp_resolve_icall",
    "il2cpp_shutdown",
    "il2cpp_method_get_param_count",
    "il2cpp_class_get_method_from_name",
    "il2cpp_runtime_invoke",
    "il2cpp_runtime_invoke_convert_args",
]

# Runtime GOT imports resolved by Android linker64 from libccr_android_rt.so
GOT_IMPORTS = [
    "ccr_android_rt_init",
    "__gxx_personality_v0",
    "ccr_il2cpp_init",
    "ccr_il2cpp_set_data_dir",
    "ccr_il2cpp_add_internal_call",
    "ccr_il2cpp_resolve_icall",
    "ccr_il2cpp_shutdown",
    "ccr_il2cpp_method_get_param_count",
    "ccr_il2cpp_class_get_method_from_name",
    "ccr_il2cpp_runtime_invoke",
    "ccr_il2cpp_runtime_invoke_convert_args",
    "ccr_op_new",
    "ccr_op_delete",
]

# ELF64 constants
EI_MAG = b"\x7fELF\x02\x01\x01" + b"\x00" * 9
ET_DYN = 3
EM_AARCH64 = 183
PT_LOAD = 1
PT_DYNAMIC = 2
PT_GNU_EH_FRAME = 0x6474E550
PT_GNU_STACK = 0x6474E551
PF_X, PF_W, PF_R = 1, 2, 4
R_AARCH64_GLOB_DAT = 1025
R_AARCH64_RELATIVE = 1027
DT_NULL, DT_NEEDED, DT_HASH, DT_STRTAB, DT_SYMTAB = 0, 1, 4, 5, 6
DT_RELA, DT_RELASZ, DT_RELAENT, DT_STRSZ, DT_SYMENT = 7, 8, 9, 10, 11
DT_SONAME, DT_INIT_ARRAY, DT_INIT_ARRAYSZ, DT_FLAGS, DT_RELACOUNT = 14, 25, 27, 30, 0x6FFFFFF9
DF_BIND_NOW = 0x8

SHT_NULL, SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA = 0, 1, 2, 3, 4
SHT_HASH, SHT_DYNAMIC, SHT_NOBITS, SHT_DYNSYM, SHT_INIT_ARRAY = 5, 6, 8, 11, 14
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR = 1, 2, 4


def align(x: int, a: int) -> int:
    return (x + a - 1) & ~(a - 1)


def enc_uleb(v: int) -> bytes:
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def enc_sleb(v: int) -> bytes:
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if (v == 0 and (b & 0x40) == 0) or (v == -1 and (b & 0x40) != 0):
            out.append(b)
            return bytes(out)
        out.append(b | 0x80)


def dec_uleb(buf: bytes, p: int) -> tuple[int, int]:
    r = s = 0
    while True:
        c = buf[p]
        p += 1
        r |= (c & 0x7F) << s
        s += 7
        if not (c & 0x80):
            return r, p


def arm64_b(src_va: int, dst_va: int) -> int:
    delta = dst_va - src_va
    if delta % 4 != 0 or not (-(1 << 27) <= delta < (1 << 27)):
        raise ValueError(f"ARM64 branch out of range: {hex(src_va)} -> {hex(dst_va)}")
    return 0x14000000 | ((delta >> 2) & 0x03FFFFFF)


def arm64_adrp(rd: int, pc: int, target_va: int) -> int:
    page_diff = (target_va & ~0xFFF) - (pc & ~0xFFF)
    if not (-(1 << 32) <= page_diff < (1 << 32)):
        raise ValueError(f"ADRP out of range: {hex(pc)} -> {hex(target_va)}")
    imm21 = (page_diff >> 12) & 0x1FFFFF
    immlo = imm21 & 3
    immhi = (imm21 >> 2) & 0x7FFFF
    return 0x90000000 | (immlo << 29) | (immhi << 5) | (rd & 31)


def arm64_add_imm(rd: int, rn: int, imm12: int) -> int:
    assert 0 <= imm12 < 0x1000
    return 0x91000000 | (imm12 << 10) | ((rn & 31) << 5) | (rd & 31)


def arm64_ldr_x_uoff(rt: int, rn: int, byte_off: int) -> int:
    assert byte_off % 8 == 0 and 0 <= byte_off < 0x8000
    return 0xF9400000 | ((byte_off >> 3) << 10) | ((rn & 31) << 5) | (rt & 31)


def arm64_br(rn: int) -> int:
    return 0xD61F0000 | ((rn & 31) << 5)


def arm64_blr(rn: int) -> int:
    return 0xD63F0000 | ((rn & 31) << 5)


def emit_tail_got_jump(pc: int, slot_va: int) -> bytes:
    """Emit ADRP x16, slot_page; LDR x16, [x16, #off]; BR x16 (12 bytes)."""
    return struct.pack(
        "<3I",
        arm64_adrp(16, pc, slot_va),
        arm64_ldr_x_uoff(16, 16, slot_va & 0xFFF),
        arm64_br(16),
    )


def emit_init_trampoline(pc: int, hdr_va: int, init_slot_va: int) -> bytes:
    """Emit ccr_init_trampoline(): ccr_android_rt_init(img_base=0, hdr_va)."""
    insns = [
        0xA9BF7BFD,  # stp x29, x30, [sp, #-16]!
        0x910003FD,  # mov x29, sp
        arm64_adrp(0, pc + 8, 0),
        arm64_add_imm(0, 0, 0),
        arm64_adrp(1, pc + 16, hdr_va),
        arm64_add_imm(1, 1, hdr_va & 0xFFF),
        arm64_adrp(16, pc + 24, init_slot_va),
        arm64_ldr_x_uoff(16, 16, init_slot_va & 0xFFF),
        arm64_blr(16),
        0xA8C17BFD,  # ldp x29, x30, [sp], #16
        0xD65F03C0,  # ret
    ]
    return struct.pack(f"<{len(insns)}I", *insns)


def sysv_hash(name: bytes) -> int:
    h = 0
    for b in name:
        h = ((h << 4) + b) & 0xFFFFFFFF
        g = h & 0xF0000000
        if g:
            h ^= g >> 24
        h &= ~g & 0xFFFFFFFF
    return h


def build_sysv_hash(names: list[bytes]) -> bytes:
    nchain = len(names)
    nbucket = max(17, nchain | 1)
    buckets = [0] * nbucket
    chains = [0] * nchain
    for idx in range(1, nchain):
        b = sysv_hash(names[idx]) % nbucket
        if buckets[b] == 0:
            buckets[b] = idx
        else:
            cur = buckets[b]
            while chains[cur] != 0:
                cur = chains[cur]
            chains[cur] = idx
    return struct.pack(f"<2I{nbucket}I{nchain}I", nbucket, nchain, *buckets, *chains)


def cfa_offset(reg: int, neg_bytes: int) -> bytes:
    """DW_CFA_offset(reg, fact) where data_align = -8."""
    assert neg_bytes < 0 and (-neg_bytes) % 8 == 0
    fact = (-neg_bytes) // 8
    if reg < 64:
        return bytes([0x80 | reg]) + enc_uleb(fact)
    return bytes([0x05]) + enc_uleb(reg) + enc_uleb(fact)


def build_eh_frame(
    im: Image,
    mem: bytearray,
    eh_va: int,
    eh_hdr_va: int,
    pers_got_va: int,
) -> tuple[bytes, bytes, dict]:
    """Convert ARM64 Mach-O __unwind_info (+ 13 Mode-3 __eh_frame FDEs) to ELF .eh_frame + .eh_frame_hdr."""
    uw = sorted(im.unwind())
    covered = im.unwind_end
    ehf_sec = im.sec("__eh_frame")
    ehf_raw = bytes(mem[ehf_sec.va : ehf_sec.va + ehf_sec.size])

    out = bytearray()
    fdes: list[tuple[int, int]] = []  # (func_va, fde_va)
    stats = {"mode0": 0, "mode2": 0, "mode3": 0, "mode4": 0, "other": 0, "lsda": 0}

    def pad4(b: bytearray) -> None:
        while len(b) % 4:
            b.append(0)

    def emit_cie(with_lsda: bool) -> int:
        cie_off = len(out)
        cie_va = eh_va + cie_off
        body = bytearray()
        body.extend(struct.pack("<IB", 0, 1))  # CIE_id=0, version=1
        aug = b"zPLR\0" if with_lsda else b"zR\0"
        body.extend(aug)
        body.extend(enc_uleb(1))  # code_alignment_factor = 1 (matches Mach-O __eh_frame advance_loc bytes)
        body.extend(enc_sleb(-8))  # data_alignment_factor = -8
        body.extend(enc_uleb(30))  # return_address_register = x30
        aug_data = bytearray()
        if with_lsda:
            # DW_EH_PE_pcrel | DW_EH_PE_sdata4 | DW_EH_PE_indirect = 0x9B
            aug_data.append(0x9B)
            pers_field_va = cie_va + 4 + len(body) + 1 + len(aug_data)
            aug_data.extend(struct.pack("<i", pers_got_va - pers_field_va))
            # LSDA encoding: DW_EH_PE_pcrel | DW_EH_PE_sdata4 = 0x1B
            aug_data.append(0x1B)
        # FDE encoding: DW_EH_PE_pcrel | DW_EH_PE_sdata4 = 0x1B
        aug_data.append(0x1B)
        body.extend(enc_uleb(len(aug_data)))
        body.extend(aug_data)
        # Initial instructions: CFA = sp + 0
        body.extend(b"\x0c" + enc_uleb(31) + enc_uleb(0))
        pad4(body)
        out.extend(struct.pack("<I", len(body)))
        out.extend(body)
        return cie_off

    cie0_off = emit_cie(False)
    cie1_off = emit_cie(True)

    # Pre-encode Mode-4 CFI sequence cache
    mode4_cache: dict[int, bytes] = {}

    def mode4_cfi(enc: int) -> bytes:
        key = enc & 0xFFF
        if key in mode4_cache:
            return mode4_cache[key]
        c = bytearray()
        # DW_CFA_def_cfa(x29, 16), x30 @ CFA-8, x29 @ CFA-16
        c.extend(b"\x0c" + enc_uleb(29) + enc_uleb(16))
        c.extend(cfa_offset(30, -8))
        c.extend(cfa_offset(29, -16))
        off = -16
        # Bits 0..4: (x19,x20), (x21,x22), (x23,x24), (x25,x26), (x27,x28)
        for pair_i, (r_lo, r_hi) in enumerate([(19, 20), (21, 22), (23, 24), (25, 26), (27, 28)]):
            if enc & (1 << pair_i):
                c.extend(cfa_offset(r_lo, off - 8))
                c.extend(cfa_offset(r_hi, off - 16))
                off -= 16
        # Bits 8..11: (d8,d9), (d10,d11), (d12,d13), (d14,d15) -> DWARF regs 72..79
        for pair_i, (r_lo, r_hi) in enumerate([(72, 73), (74, 75), (76, 77), (78, 79)]):
            if enc & (1 << (8 + pair_i)):
                c.extend(cfa_offset(r_lo, off - 8))
                c.extend(cfa_offset(r_hi, off - 16))
                off -= 16
        res = bytes(c)
        mode4_cache[key] = res
        return res

    def emit_fde(func_va: int, func_len: int, cfi: bytes, lsda_va: int) -> None:
        fde_off = len(out)
        fde_va = eh_va + fde_off
        use_lsda = lsda_va != 0
        cie_off = cie1_off if use_lsda else cie0_off
        body = bytearray()
        cie_ptr_pos = fde_va + 4
        body.extend(struct.pack("<I", cie_ptr_pos - (eh_va + cie_off)))
        pc_begin_va = fde_va + 4 + len(body)
        body.extend(struct.pack("<i", func_va - pc_begin_va))
        body.extend(struct.pack("<I", func_len))
        if use_lsda:
            body.extend(enc_uleb(4))
            lsda_pos = fde_va + 4 + len(body)
            body.extend(struct.pack("<i", lsda_va - lsda_pos))
        else:
            body.extend(enc_uleb(0))
        body.extend(cfi)
        pad4(body)
        out.extend(struct.pack("<I", len(body)))
        out.extend(body)
        fdes.append((func_va, fde_va))
        if use_lsda:
            stats["lsda"] += 1

    def parse_mode3_cfi(eh_off: int) -> tuple[bytes, int]:
        """Extract raw CFI bytecode and original range from a Mach-O __eh_frame FDE (DW_EH_PE_pcrel | absptr)."""
        length = struct.unpack_from("<I", ehf_raw, eh_off)[0]
        body_off = eh_off + 4
        body_end = body_off + length
        # Skip CIE_ptr(4), pc_begin(8), pc_range(8)
        pc_range = struct.unpack_from("<Q", ehf_raw, body_off + 12)[0]
        aug_len, p = dec_uleb(ehf_raw, body_off + 20)
        cfi = ehf_raw[p + aug_len : body_end]
        return cfi, int(pc_range)

    for i, (f, enc, lsda) in enumerate(uw):
        end = uw[i + 1][0] if i + 1 < len(uw) else covered
        flen = max(0, end - f)
        if flen == 0:
            continue
        mode = (enc >> 24) & 0xF
        if mode == 0:
            stats["mode0"] += 1
            continue
        if mode == 4:
            stats["mode4"] += 1
            emit_fde(f, flen, mode4_cfi(enc), lsda)
        elif mode == 2:
            stats["mode2"] += 1
            stack_sz = ((enc >> 12) & 0xFFF) * 16
            cfi = (b"\x0e" + enc_uleb(stack_sz)) if stack_sz else b""
            emit_fde(f, flen, cfi, lsda)
        elif mode == 3:
            stats["mode3"] += 1
            eh_off = enc & 0xFFFFFF
            cfi, orig_len = parse_mode3_cfi(eh_off)
            emit_fde(f, orig_len if orig_len else flen, cfi, lsda)
        else:
            stats["other"] += 1

    # Terminator zero-length CIE
    out.extend(b"\x00\x00\x00\x00")

    # Build .eh_frame_hdr (version=1, eh_frame_ptr_enc=0x1B, fde_count_enc=0x03, table_enc=0x3B)
    fdes.sort(key=lambda x: x[0])
    hdr = bytearray()
    hdr.extend(struct.pack("<4B", 1, 0x1B, 0x03, 0x3B))
    hdr.extend(struct.pack("<i", eh_va - (eh_hdr_va + 4)))
    hdr.extend(struct.pack("<I", len(fdes)))
    for f_va, fde_va in fdes:
        hdr.extend(struct.pack("<ii", f_va - eh_hdr_va, fde_va - eh_hdr_va))

    stats["total_fdes"] = len(fdes)
    return bytes(out), bytes(hdr), stats


def audit_reachable_binds(im: Image, mem: bytearray) -> dict:
    """Compute exact reachable non-plugin Mach-O stubs & GOT binds for relink_report.json."""
    txt = im.sec("__text")
    il = im.sec("il2cpp")
    stb = im.sec("__stubs")
    fs = sorted(im.function_starts())

    def fn_range(addr: int):
        i = bisect.bisect_right(fs, addr) - 1
        if i < 0:
            return None
        return (fs[i], fs[i + 1] if i + 1 < len(fs) else il.va + il.size)

    bind_by_va = {a: sym for a, sym, _, _ in im.binds()}
    stub_to_sym: dict[int, str] = {}
    for pc in range(stb.va, stb.va + stb.size, 12):
        i0, i1, _ = struct.unpack_from("<3I", mem, pc)
        if (i0 & 0x9F00001F) == 0x90000010 and (i1 & 0xFFC003FF) == 0xF9400210:
            imm = (((i0 >> 5) & 0x7FFFF) << 2) | ((i0 >> 29) & 3)
            if imm & 0x100000:
                imm -= 0x200000
            va = (pc & ~0xFFF) + (imm << 12) + (((i1 >> 10) & 0xFFF) << 3)
            if va in bind_by_va:
                stub_to_sym[pc] = bind_by_va[va]

    ex = im.exports()
    patched_funcs = {a for a, _, _ in OP_PATCHES} | {a for a, _ in OBJC_DIRECT_PATCHES} | {a for a, _ in GAME_PATCHES}

    il_to_lib = set()
    stubs_hit = set()
    got_hit = set()
    vis = set()
    q = deque()

    def scan_range(s: int, e: int, follow_calls: bool):
        last_adrp = {}
        for pc in range(s, e, 4):
            insn = struct.unpack_from("<I", mem, pc)[0]
            op = insn >> 26
            if op in (0x25, 0x05):
                imm = insn & 0x3FFFFFF
                if imm & 0x2000000:
                    imm -= 0x4000000
                tgt = pc + (imm << 2)
                if stb.va <= tgt < stb.va + stb.size:
                    if tgt in stub_to_sym:
                        stubs_hit.add(stub_to_sym[tgt])
                elif txt.va <= tgt < txt.va + txt.size:
                    if PLUGIN_LO <= tgt < PLUGIN_HI or tgt in patched_funcs:
                        continue
                    if not follow_calls:
                        if LIBIL2CPP_LO <= tgt < LIBIL2CPP_HI:
                            il_to_lib.add(tgt)
                    else:
                        if tgt < LIBIL2CPP_LO and tgt not in (0x2E808,):
                            # Boehm GC / ICF helpers are pure; skip Apple operator new/delete (patched)
                            if tgt in {a for a, _, _ in OP_PATCHES}:
                                continue
                        r = fn_range(tgt)
                        if r and r[0] not in vis and r[0] not in patched_funcs:
                            vis.add(r[0])
                            q.append(r)
            elif (insn & 0x9F000000) == 0x90000000:
                rd = insn & 31
                imm = (((insn >> 5) & 0x7FFFF) << 2) | ((insn >> 29) & 3)
                if imm & 0x100000:
                    imm -= 0x200000
                last_adrp[rd] = (pc & ~0xFFF) + (imm << 12)
            elif (insn & 0xFFC00000) == 0xF9400000:
                rn = (insn >> 5) & 31
                if rn in last_adrp:
                    va = last_adrp[rn] + (((insn >> 10) & 0xFFF) << 3)
                    if va in bind_by_va:
                        got_hit.add(bind_by_va[va])

    # Scan il2cpp excluding patched _objc_* functions
    patched_ranges = sorted(r for a in patched_funcs if (r := fn_range(a)))
    cur = il.va
    il_end = il.va + il.size
    for ps, pe in patched_ranges:
        if pe <= cur or ps >= il_end:
            continue
        if ps > cur:
            scan_range(cur, min(ps, il_end), False)
        cur = max(cur, min(pe, il_end))
    if cur < il_end:
        scan_range(cur, il_end, False)
    for a in list(ex.values()):
        if LIBIL2CPP_LO <= a < LIBIL2CPP_HI:
            r = fn_range(a)
            if r and r[0] not in vis:
                vis.add(r[0])
                q.append(r)
    for a in il_to_lib:
        r = fn_range(a)
        if r and r[0] not in vis:
            vis.add(r[0])
            q.append(r)
    while q:
        s, e = q.popleft()
        scan_range(s, e, True)

    return {
        "stubs_reachable": sorted(stubs_hit),
        "got_reachable": sorted(got_hit),
        "funcs_visited": len(vis),
    }


def collect_plugin_targets(im: Image, mem: bytearray) -> list[int]:
    """Find every unique plugin target in [PLUGIN_LO, PLUGIN_HI) called from il2cpp."""
    il = im.sec("il2cpp")
    targets = set()
    for pc in range(il.va, il.va + il.size, 4):
        insn = struct.unpack_from("<I", mem, pc)[0]
        if (insn >> 26) in (0x25, 0x05):
            imm = insn & 0x3FFFFFF
            if imm & 0x2000000:
                imm -= 0x4000000
            tgt = pc + (imm << 2)
            if PLUGIN_LO <= tgt < PLUGIN_HI:
                targets.add(tgt)
    return sorted(targets)


def relink(src: Path, out: Path, report_path: Path | None = None) -> dict:
    raw = src.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    magic, cputype = struct.unpack_from("<II", raw, 0)
    if magic != 0xFEEDFACF or cputype != 0x0100000C:
        raise ValueError(f"Expected ARM64 Mach-O (0xfeedfacf, 0x0100000c), got {hex(magic)}, {hex(cputype)}")
    if digest != TESTED_UF_SHA256:
        raise ValueError(f"Unrecognized UnityFramework SHA-256: {digest} (expected {TESTED_UF_SHA256})")

    im = Image(str(src))
    mem = im.mem()
    # Sanity-check Mach-O layout matches tested profile
    text_seg = next(s for s in im.segs if s.name == "__TEXT")
    dc_seg = next(s for s in im.segs if s.name == "__DATA_CONST")
    data_seg = next(s for s in im.segs if s.name == "__DATA")
    assert text_seg.va == 0 and text_seg.vs == TEXT_END
    assert dc_seg.va == DATA_CONST_VA and dc_seg.va + dc_seg.vs == DATA_CONST_END
    assert data_seg.va == DATA_VA and data_seg.fs == DATA_FILE_END - DATA_VA
    assert data_seg.va + data_seg.vs == DATA_MEM_END

    # Confirm zero TLV (__thread_vars)
    assert not any(s.name == "__thread_vars" for s in im.secs), "Unexpected Mach-O TLV section!"

    # Audit reachable binds before patching
    bind_audit = audit_reachable_binds(im, mem)

    # Verify operator new/delete fingerprints
    for va, _kind, expected_insn in OP_PATCHES:
        got_insn = struct.unpack_from("<I", mem, va)[0]
        if got_insn != expected_insn:
            raise ValueError(f"Unexpected instruction at {hex(va)}: {hex(got_insn)} != {hex(expected_insn)}")

    for va, expected_insn, new_insn in CODE_EDITS:
        got_insn = struct.unpack_from("<I", mem, va)[0]
        if got_insn != expected_insn:
            raise ValueError(f"Unexpected instruction at {hex(va)}: {hex(got_insn)} != {hex(expected_insn)}")
        struct.pack_into("<I", mem, va, new_insn)

    # Collect all plugin + direct-objc + game patch sites
    plugin_addrs = collect_plugin_targets(im, mem)
    assert len(plugin_addrs) == 61, f"Expected 61 plugin targets, got {len(plugin_addrs)}"
    plugin_entries = [(a, f"plugin_{hex(a)}") for a in plugin_addrs]
    plugin_entries += [(a, name) for a, name in OBJC_DIRECT_PATCHES]
    plugin_entries += [(a, name) for a, name in GAME_PATCHES]

    # Collect Mach-O exports (all _il2cpp_* stripped of leading '_')
    ex = im.exports()
    il2cpp_exports = {k[1:]: v for k, v in sorted(ex.items()) if k.startswith("_il2cpp_")}
    assert len(il2cpp_exports) == 232, f"Expected 232 il2cpp_* exports, got {len(il2cpp_exports)}"

    # Collect Mach-O binds & rebases (skip weak self-defined symbols)
    rebases_all = im.rebases()
    bind_list = []
    bind_slots = set()
    str_buf = bytearray()
    str_offs: dict[str, int] = {}

    def add_str(s: str) -> int:
        if s not in str_offs:
            str_offs[s] = len(str_buf)
            str_buf.extend(s.encode("utf-8") + b"\x00")
        return str_offs[s]

    rset = set(rebases_all)
    for va, sym, addend, _kind in im.binds():
        if sym == "dyld_stub_binder":
            continue
        if va in rset and sym in ex:
            continue
        if not (DATA_CONST_VA <= va < DATA_FILE_END):
            continue
        bind_list.append((va, add_str(sym), addend))
        bind_slots.add(va)

    rel_rebases = sorted(a for a in rebases_all if DATA_CONST_VA <= a < DATA_FILE_END and a not in bind_slots)

    # Filter __mod_init_func to libil2cpp + GC constructors [0xb35000..0xd00000)
    mi_sec = im.sec("__mod_init_func")
    inits = [
        struct.unpack_from("<Q", mem, a)[0]
        for a in range(mi_sec.va, mi_sec.va + mi_sec.size, 8)
    ]
    libil2cpp_inits = [a for a in inits if LIBIL2CPP_INIT_LO <= a < LIBIL2CPP_INIT_HI]
    assert len(libil2cpp_inits) == 24, f"Expected 24 libil2cpp/GC inits, got {len(libil2cpp_inits)}"

    # Self-export table for weak fallback in runtime
    export_entries = sorted((add_str(n), va) for n, va in ex.items())

    # ------------------------------------------------------------------
    # Plan virtual addresses for PT_LOAD #2 (.ccr_text), #3 (RO), #4 (RW)
    # ------------------------------------------------------------------
    ccr_text_va = align(DATA_MEM_END, PAGE_ALIGN)  # 0x2270000
    # Size estimate for .ccr_text: init(44) + wrapped(5*12=60) + ops(4*12=48) + plugins(82*12=984)
    ccr_text_size = align(44 + len(WRAPPED_IL2CPP) * 12 + len(OP_PATCHES) * 12 + len(plugin_entries) * 12 + 64, 0x100)
    ccr_ro_va = align(ccr_text_va + ccr_text_size, PAGE_ALIGN)

    # Symbol table (.dynsym) and string table (.dynstr)
    # Order: [0]=UNDEF, [1..len(GOT_IMPORTS)]=imported UND, [..]=exported funcs
    dyn_names: list[bytes] = [b""]
    dynstr = bytearray(b"\x00")
    dynstr_off: dict[bytes, int] = {b"": 0}

    def add_dynstr(s: bytes) -> int:
        if s not in dynstr_off:
            dynstr_off[s] = len(dynstr)
            dynstr.extend(s + b"\x00")
        return dynstr_off[s]

    soname_off = add_dynstr(b"libil2cpp.so")
    needed_offs = [
        add_dynstr(b"libccr_android_rt.so"),
        add_dynstr(b"libc.so"),
        add_dynstr(b"libm.so"),
        add_dynstr(b"libdl.so"),
        add_dynstr(b"liblog.so"),
    ]

    syms: list[tuple[int, int, int, int, int, int]] = [(0, 0, 0, 0, 0, 0)]  # STN_UNDEF
    got_sym_idx: dict[str, int] = {}
    for gname in GOT_IMPORTS:
        nb = gname.encode("ascii")
        got_sym_idx[gname] = len(syms)
        dyn_names.append(nb)
        # STB_GLOBAL=1, STT_FUNC=2 (object for __gxx_personality_v0 is fine as STT_FUNC)
        syms.append((add_dynstr(nb), (1 << 4) | 2, 0, 0, 0, 0))

    # Reserve wrapped il2cpp export VAs inside .ccr_text
    init_tramp_va = ccr_text_va
    wrapped_va: dict[str, int] = {}
    cur_t = init_tramp_va + 44
    cur_t = align(cur_t, 16)
    for wn in WRAPPED_IL2CPP:
        wrapped_va[wn] = cur_t
        cur_t += 12
    op_tramp_va: dict[int, int] = {}
    for va, _kind, _exp in OP_PATCHES:
        op_tramp_va[va] = cur_t
        cur_t += 12
    plug_tramp_va: dict[int, int] = {}
    for va, _name in plugin_entries:
        plug_tramp_va[va] = cur_t
        cur_t += 12
    assert cur_t <= ccr_text_va + ccr_text_size

    for ename, eva in il2cpp_exports.items():
        nb = ename.encode("ascii")
        dyn_names.append(nb)
        val = wrapped_va[ename] if ename in wrapped_va else eva
        syms.append((add_dynstr(nb), (1 << 4) | 2, 0, 1, val, 0))

    # Export ccr_get_android_header (points to ccr_hdr_va helper? Better: function returning hdr_va!)
    # Wait: emit a tiny 12-byte getter right after plug_tramp_va!
    hdr_getter_va = align(cur_t, 4)
    assert hdr_getter_va + 12 <= ccr_text_va + ccr_text_size
    dyn_names.append(b"ccr_get_android_header")
    syms.append((add_dynstr(b"ccr_get_android_header"), (1 << 4) | 2, 0, 1, hdr_getter_va, 12))

    # Build .hash and .dynsym bytes
    hash_bytes = build_sysv_hash(dyn_names)
    dynsym_bytes = b"".join(struct.pack("<IBBHQQ", *s) for s in syms)

    # Pre-calculate RW segment placement (we know exact size of all RO items except .eh_frame,
    # and we know exact count of FDEs for .eh_frame_hdr — compute .eh_frame AFTER fixing ro_va,
    # OR place .ccr_rw right after a padded RO segment!).
    # Exact sizes of RO items before .eh_frame_hdr:
    n_rel_dyn = len(rel_rebases) + 1 + len(GOT_IMPORTS)  # rebases + .init_array[0] + GOT_IMPORTS
    rela_size = n_rel_dyn * 24

    # CcrAndroidHeader (128 bytes)
    HDR_SIZE = 128
    binds_bytes = b"".join(struct.pack("<QQq", va, noff, addend) for va, noff, addend in bind_list)
    inits_bytes = struct.pack(f"<{len(libil2cpp_inits)}Q", *libil2cpp_inits)
    exports_bytes = b"".join(struct.pack("<QQ", noff, va) for noff, va in export_entries)
    plug_va_bytes = struct.pack(f"<{len(plugin_entries)}Q", *(va for va, _ in plugin_entries))
    raw_strs_bytes = bytes(str_buf)

    ro_off = 0
    hash_off = ro_off; ro_off = align(ro_off + len(hash_bytes), 8)
    dynsym_off = ro_off; ro_off = align(ro_off + len(dynsym_bytes), 8)
    dynstr_off_in_ro = ro_off; ro_off = align(ro_off + len(dynstr), 8)
    rela_off = ro_off; ro_off = align(ro_off + rela_size, 8)
    hdr_off = ro_off; ro_off = align(ro_off + HDR_SIZE, 8)
    binds_off = ro_off; ro_off = align(ro_off + len(binds_bytes), 8)
    inits_off = ro_off; ro_off = align(ro_off + len(inits_bytes), 8)
    exports_off = ro_off; ro_off = align(ro_off + len(exports_bytes), 8)
    plug_va_off = ro_off; ro_off = align(ro_off + len(plug_va_bytes), 8)
    strs_off = ro_off; ro_off = align(ro_off + len(raw_strs_bytes), 8)
    eh_hdr_off = ro_off

    # Estimate upper bound for .eh_frame_hdr + .eh_frame, then build with exact eh_va/pers_got_va
    # Actually place RW segment AFTER building .eh_frame! No: pers_got_va is in RW, so use a fixed
    # aligned placeholder gap (4 MB is plenty for ~72k FDEs ~2.5 MB; compute exact first with dummy pers_got_va!).
    eh_hdr_va = ccr_ro_va + eh_hdr_off
    eh_tmp, eh_hdr_tmp, _ = build_eh_frame(im, mem, eh_hdr_va + 0x100000, eh_hdr_va, ccr_ro_va)
    eh_off = align(eh_hdr_off + len(eh_hdr_tmp), 8)
    eh_va = ccr_ro_va + eh_off
    ccr_ro_size = eh_off + len(eh_tmp)
    ccr_rw_va = align(ccr_ro_va + ccr_ro_size, PAGE_ALIGN)

    # Layout PT_LOAD #4 (RW): .init_array, .dynamic, .ccr_got, .ccr_plugins
    init_arr_va = ccr_rw_va
    dyn_entries_count = 14 + len(needed_offs)
    dyn_va = align(init_arr_va + 8, 8)
    got_va = align(dyn_va + dyn_entries_count * 16, 8)
    got_slot_va = {name: got_va + i * 8 for i, name in enumerate(GOT_IMPORTS)}
    plugins_va = align(got_va + len(GOT_IMPORTS) * 8, 8)
    ccr_rw_size = (plugins_va - ccr_rw_va) + len(plugin_entries) * 8

    # Now rebuild .eh_frame + .eh_frame_hdr with exact eh_va, eh_hdr_va, and pers_got_va!
    eh_bytes, eh_hdr_bytes, eh_stats = build_eh_frame(
        im, mem, eh_va, eh_hdr_va, got_slot_va["__gxx_personality_v0"]
    )
    assert len(eh_bytes) == len(eh_tmp) and len(eh_hdr_bytes) == len(eh_hdr_tmp)

    # ------------------------------------------------------------------
    # Assemble PT_LOAD #2 (.ccr_text) and apply in-place __TEXT branch patches
    # ------------------------------------------------------------------
    ccr_hdr_va = ccr_ro_va + hdr_off
    ccr_text = bytearray(ccr_text_size)

    def put_text(va: int, data: bytes) -> None:
        o = va - ccr_text_va
        ccr_text[o : o + len(data)] = data

    put_text(init_tramp_va, emit_init_trampoline(init_tramp_va, ccr_hdr_va, got_slot_va["ccr_android_rt_init"]))
    for wn in WRAPPED_IL2CPP:
        put_text(wrapped_va[wn], emit_tail_got_jump(wrapped_va[wn], got_slot_va["ccr_" + wn]))
    for va, kind, _exp in OP_PATCHES:
        tva = op_tramp_va[va]
        put_text(tva, emit_tail_got_jump(tva, got_slot_va["ccr_" + kind]))
        struct.pack_into("<I", mem, va, arm64_b(va, tva))
    for i, (va, _name) in enumerate(plugin_entries):
        tva = plug_tramp_va[va]
        slot = plugins_va + i * 8
        put_text(tva, emit_tail_got_jump(tva, slot))
        struct.pack_into("<I", mem, va, arm64_b(va, tva))
    # ccr_get_android_header(): ADRP x0, hdr; ADD x0, x0, #off; RET
    put_text(
        hdr_getter_va,
        struct.pack(
            "<3I",
            arm64_adrp(0, hdr_getter_va, ccr_hdr_va),
            arm64_add_imm(0, 0, ccr_hdr_va & 0xFFF),
            0xD65F03C0,
        ),
    )

    # ------------------------------------------------------------------
    # Assemble .rela.dyn (R_AARCH64_RELATIVE first, then R_AARCH64_GLOB_DAT)
    # ------------------------------------------------------------------
    rela = bytearray()
    for a in rel_rebases:
        orig_ptr = struct.unpack_from("<Q", mem, a)[0]
        rela.extend(struct.pack("<QQQ", a, R_AARCH64_RELATIVE, orig_ptr))
    rela.extend(struct.pack("<QQq", init_arr_va, R_AARCH64_RELATIVE, init_tramp_va))
    rel_count = len(rel_rebases) + 1
    for gname in GOT_IMPORTS:
        r_info = (got_sym_idx[gname] << 32) | R_AARCH64_GLOB_DAT
        rela.extend(struct.pack("<QQq", got_slot_va[gname], r_info, 0))
    assert len(rela) == rela_size

    # ------------------------------------------------------------------
    # Assemble CcrAndroidHeader (128 bytes)
    # ------------------------------------------------------------------
    il_sec = im.sec("il2cpp")
    hdr_bytes = struct.pack(
        "<6I13Q",
        0x41524343,                # 0: magic "CCRA"
        1,                         # 4: version
        len(bind_list),            # 8: nbinds
        len(libil2cpp_inits),      # 12: ninits
        len(export_entries),       # 16: nexports
        len(plugin_entries),       # 20: nplugins
        il_sec.va,                 # 24: il2cpp_va
        il_sec.size,               # 32: il2cpp_size
        ccr_ro_va + binds_off,     # 40: binds_va
        ccr_ro_va + strs_off,      # 48: strs_va
        ccr_ro_va + inits_off,     # 56: inits_va
        ccr_ro_va + exports_off,   # 64: exports_va
        ccr_ro_va + plug_va_off,   # 72: plugin_vas_va
        plugins_va,                # 80: plugin_slots_va
        il2cpp_exports["il2cpp_init"],              # 88
        il2cpp_exports["il2cpp_set_data_dir"],      # 96
        il2cpp_exports["il2cpp_add_internal_call"], # 104
        il2cpp_exports["il2cpp_resolve_icall"],     # 112
        il2cpp_exports["il2cpp_shutdown"],          # 120
    )
    assert len(hdr_bytes) == HDR_SIZE

    # Assemble PT_LOAD #3 (RO)
    ccr_ro = bytearray(ccr_ro_size)
    ccr_ro[hash_off : hash_off + len(hash_bytes)] = hash_bytes
    ccr_ro[dynsym_off : dynsym_off + len(dynsym_bytes)] = dynsym_bytes
    ccr_ro[dynstr_off_in_ro : dynstr_off_in_ro + len(dynstr)] = dynstr
    ccr_ro[rela_off : rela_off + len(rela)] = rela
    ccr_ro[hdr_off : hdr_off + len(hdr_bytes)] = hdr_bytes
    ccr_ro[binds_off : binds_off + len(binds_bytes)] = binds_bytes
    ccr_ro[inits_off : inits_off + len(inits_bytes)] = inits_bytes
    ccr_ro[exports_off : exports_off + len(exports_bytes)] = exports_bytes
    ccr_ro[plug_va_off : plug_va_off + len(plug_va_bytes)] = plug_va_bytes
    ccr_ro[strs_off : strs_off + len(raw_strs_bytes)] = raw_strs_bytes
    ccr_ro[eh_hdr_off : eh_hdr_off + len(eh_hdr_bytes)] = eh_hdr_bytes
    ccr_ro[eh_off : eh_off + len(eh_bytes)] = eh_bytes

    # Assemble .dynamic
    dyn = bytearray()
    for noff in needed_offs:
        dyn.extend(struct.pack("<QQ", DT_NEEDED, noff))
    dyn.extend(struct.pack("<QQ", DT_SONAME, soname_off))
    dyn.extend(struct.pack("<QQ", DT_INIT_ARRAY, init_arr_va))
    dyn.extend(struct.pack("<QQ", DT_INIT_ARRAYSZ, 8))
    dyn.extend(struct.pack("<QQ", DT_HASH, ccr_ro_va + hash_off))
    dyn.extend(struct.pack("<QQ", DT_STRTAB, ccr_ro_va + dynstr_off_in_ro))
    dyn.extend(struct.pack("<QQ", DT_SYMTAB, ccr_ro_va + dynsym_off))
    dyn.extend(struct.pack("<QQ", DT_STRSZ, len(dynstr)))
    dyn.extend(struct.pack("<QQ", DT_SYMENT, 24))
    dyn.extend(struct.pack("<QQ", DT_RELA, ccr_ro_va + rela_off))
    dyn.extend(struct.pack("<QQ", DT_RELASZ, len(rela)))
    dyn.extend(struct.pack("<QQ", DT_RELAENT, 24))
    dyn.extend(struct.pack("<QQ", DT_RELACOUNT, rel_count))
    dyn.extend(struct.pack("<QQ", DT_FLAGS, DF_BIND_NOW))
    dyn.extend(struct.pack("<QQ", DT_NULL, 0))
    assert len(dyn) == dyn_entries_count * 16

    # Assemble PT_LOAD #4 (RW)
    ccr_rw = bytearray(ccr_rw_size)
    struct.pack_into("<Q", ccr_rw, 0, init_tramp_va)
    ccr_rw[dyn_va - ccr_rw_va : dyn_va - ccr_rw_va + len(dyn)] = dyn

    # Compute file offsets for all 5 PT_LOAD segments (keeping offset % 0x10000 == vaddr % 0x10000)
    off0 = 0
    off1 = DATA_CONST_VA  # 0x1d18000
    off2 = align(off1 + (DATA_FILE_END - DATA_CONST_VA), PAGE_ALIGN)  # 0x1f30000
    off3 = align(off2 + ccr_text_size, PAGE_ALIGN)
    off4 = align(off3 + ccr_ro_size, PAGE_ALIGN)
    shoff = align(off4 + ccr_rw_size, 8)

    # Minimal section headers for llvm-readelf / llvm-dwarfdump / llvm-objdump
    shstr = bytearray(b"\x00")
    def sname(n: bytes) -> int:
        o = len(shstr)
        shstr.extend(n + b"\x00")
        return o

    # (name, type, flags, addr, offset, size, link, info, addralign, entsize)
    sh_defs = [
        (b"", SHT_NULL, 0, 0, 0, 0, 0, 0, 0, 0),
        (b".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, 0x6EC0, 0x6EC0, TEXT_END - 0x6EC0, 0, 0, 16, 0),
        (b".data", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, DATA_CONST_VA, off1, DATA_FILE_END - DATA_CONST_VA, 0, 0, 16, 0),
        (b".bss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, DATA_FILE_END, off1 + (DATA_FILE_END - DATA_CONST_VA), DATA_MEM_END - DATA_FILE_END, 0, 0, 16, 0),
        (b".ccr_text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, ccr_text_va, off2, ccr_text_size, 0, 0, 16, 0),
        (b".hash", SHT_HASH, SHF_ALLOC, ccr_ro_va + hash_off, off3 + hash_off, len(hash_bytes), 6, 0, 8, 4),
        (b".dynsym", SHT_DYNSYM, SHF_ALLOC, ccr_ro_va + dynsym_off, off3 + dynsym_off, len(dynsym_bytes), 7, 1, 8, 24),
        (b".dynstr", SHT_STRTAB, SHF_ALLOC, ccr_ro_va + dynstr_off_in_ro, off3 + dynstr_off_in_ro, len(dynstr), 0, 0, 1, 0),
        (b".rela.dyn", SHT_RELA, SHF_ALLOC, ccr_ro_va + rela_off, off3 + rela_off, len(rela), 6, 0, 8, 24),
        (b".ccr_rodata", SHT_PROGBITS, SHF_ALLOC, ccr_ro_va + hdr_off, off3 + hdr_off, eh_hdr_off - hdr_off, 0, 0, 8, 0),
        (b".eh_frame_hdr", SHT_PROGBITS, SHF_ALLOC, eh_hdr_va, off3 + eh_hdr_off, len(eh_hdr_bytes), 0, 0, 4, 0),
        (b".eh_frame", SHT_PROGBITS, SHF_ALLOC, eh_va, off3 + eh_off, len(eh_bytes), 0, 0, 8, 0),
        (b".init_array", SHT_INIT_ARRAY, SHF_ALLOC | SHF_WRITE, init_arr_va, off4, 8, 0, 0, 8, 8),
        (b".dynamic", SHT_DYNAMIC, SHF_ALLOC | SHF_WRITE, dyn_va, off4 + (dyn_va - ccr_rw_va), len(dyn), 7, 0, 8, 16),
        (b".ccr_got", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, got_va, off4 + (got_va - ccr_rw_va), len(GOT_IMPORTS) * 8 + len(plugin_entries) * 8, 0, 0, 8, 0),
        (b".shstrtab", SHT_STRTAB, 0, 0, 0, 0, 0, 0, 1, 0),
    ]
    sh_name_offs = [sname(d[0]) for d in sh_defs]
    shstr_off = align(shoff + len(sh_defs) * 64, 1)
    sh_defs[-1] = (b".shstrtab", SHT_STRTAB, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0)

    # Program headers (8)
    phdrs = [
        (PT_LOAD, PF_R | PF_X, off0, 0, 0, TEXT_END, TEXT_END, PAGE_ALIGN),
        (PT_LOAD, PF_R | PF_W, off1, DATA_CONST_VA, DATA_CONST_VA, DATA_FILE_END - DATA_CONST_VA, DATA_MEM_END - DATA_CONST_VA, PAGE_ALIGN),
        (PT_LOAD, PF_R | PF_X, off2, ccr_text_va, ccr_text_va, ccr_text_size, ccr_text_size, PAGE_ALIGN),
        (PT_LOAD, PF_R, off3, ccr_ro_va, ccr_ro_va, ccr_ro_size, ccr_ro_size, PAGE_ALIGN),
        (PT_LOAD, PF_R | PF_W, off4, ccr_rw_va, ccr_rw_va, ccr_rw_size, ccr_rw_size, PAGE_ALIGN),
        (PT_DYNAMIC, PF_R | PF_W, off4 + (dyn_va - ccr_rw_va), dyn_va, dyn_va, len(dyn), len(dyn), 8),
        (PT_GNU_EH_FRAME, PF_R, off3 + eh_hdr_off, eh_hdr_va, eh_hdr_va, len(eh_hdr_bytes), len(eh_hdr_bytes), 4),
        (PT_GNU_STACK, PF_R | PF_W, 0, 0, 0, 0, 0, 16),
    ]

    ehdr = struct.pack(
        "<16sHHIQQQIHHHHHH",
        EI_MAG, ET_DYN, EM_AARCH64, 1, 0, 64, shoff, 0,
        64, 56, len(phdrs), 64, len(sh_defs), len(sh_defs) - 1,
    )
    ph_bytes = b"".join(struct.pack("<II6Q", *p) for p in phdrs)
    # Write ELF header + program headers at offset 0 of mem (well before __text at 0x6ec0)
    assert 64 + len(ph_bytes) < 0x6EC0
    mem[0:64] = ehdr
    mem[64 : 64 + len(ph_bytes)] = ph_bytes

    # Assemble final file
    total_size = shstr_off + len(shstr)
    elf = bytearray(total_size)
    elf[off0 : off0 + TEXT_END] = mem[0:TEXT_END]
    elf[off1 : off1 + (DATA_FILE_END - DATA_CONST_VA)] = mem[DATA_CONST_VA:DATA_FILE_END]
    elf[off2 : off2 + ccr_text_size] = ccr_text
    elf[off3 : off3 + ccr_ro_size] = ccr_ro
    elf[off4 : off4 + ccr_rw_size] = ccr_rw
    for idx, d in enumerate(sh_defs):
        struct.pack_into(
            "<IIQQQQIIQQ",
            elf,
            shoff + idx * 64,
            sh_name_offs[idx], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9],
        )
    elf[shstr_off : shstr_off + len(shstr)] = shstr

    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(elf)

    report = {
        "source_sha256": digest,
        "output": str(out),
        "output_size": len(elf),
        "il2cpp_exports": len(il2cpp_exports),
        "macho_binds_total": len(bind_list),
        "macho_rel_rebases": len(rel_rebases),
        "libil2cpp_inits": len(libil2cpp_inits),
        "op_patches": [hex(va) for va, _, _ in OP_PATCHES],
        "plugin_patches": [{"va": hex(va), "name": name} for va, name in plugin_entries],
        "eh_frame_stats": eh_stats,
        "got_imports": GOT_IMPORTS,
        "reachable_audit": bind_audit,
        "segments": {
            "ccr_text_va": hex(ccr_text_va),
            "ccr_ro_va": hex(ccr_ro_va),
            "ccr_rw_va": hex(ccr_rw_va),
            "eh_hdr_va": hex(eh_hdr_va),
            "eh_va": hex(eh_va),
            "hdr_va": hex(ccr_hdr_va),
            "plugins_va": hex(plugins_va),
        },
    }
    if report_path is not None:
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main() -> int:
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <UnityFramework> <out_libil2cpp.so> [report.json]", file=sys.stderr)
        return 2
    src = Path(sys.argv[1])
    out = Path(sys.argv[2])
    rep = Path(sys.argv[3]) if len(sys.argv) > 3 else out.parent / "relink_report.json"
    info = relink(src, out, rep)
    print(
        f"Relinked {out} ({info['output_size']:,} bytes): "
        f"{info['il2cpp_exports']} il2cpp_* exports, {info['macho_binds_total']} binds, "
        f"{info['macho_rel_rebases']} rebases, {info['eh_frame_stats']['total_fdes']} FDEs "
        f"({info['eh_frame_stats']['lsda']} LSDA), {len(info['plugin_patches'])} plugin patches"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
