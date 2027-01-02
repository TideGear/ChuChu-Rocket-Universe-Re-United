"""Static recompiler / relinker: macOS x86-64 GameAssembly.dylib  ->  Windows x64 GameAssembly.dll

The instruction stream is already x86-64, so instructions are kept; everything around them is rebuilt:
  * segments are laid out in a PE image (relative distances preserved so RIP-relative code stays valid)
  * dyld rebases       -> PE base relocations
  * dyld binds         -> table resolved by CcrRuntime.dll (SysV-ABI implementations of the macOS imports)
  * compact unwind     -> .pdata/.xdata (version 2) with a personality that interprets the original LSDAs
  * trailing noreturn calls -> trampolines, so return addresses never land in the following function
  * il2cpp_* exports   -> forwarded to ABI thunks in CcrRuntime.dll
"""
import sys, os, struct, bisect, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from machlib import Image, uleb

src, out = sys.argv[1], sys.argv[2]
DELTA = 0x1000                      # rva = mach-o vm address + DELTA
BASE = 0x180000000
im = Image(src); mem = im.mem()
text = next(s for s in im.segs if s.name == '__TEXT'); data = next(s for s in im.segs if s.name == '__DATA')
assert text.va == 0 and data.va == text.vs
al = lambda x, a: (x + a - 1) & ~(a - 1)

# ---- relocations -------------------------------------------------------------------------------
relocs = []
for a in im.rebases():
    v = struct.unpack_from('<Q', mem, a)[0]
    assert data.va <= a < data.va + data.vs and 0 <= v <= data.va + data.vs, hex(a)
    struct.pack_into('<Q', mem, a, BASE + DELTA + v); relocs.append(a + DELTA)
rset = set(relocs)

# ---- new code section (.ccr) --------------------------------------------------------------------
CCR = al(data.va + data.vs + DELTA, 0x1000)
ccr = bytearray(); xd = bytearray(); pdata = []
def rel(section_off, target_rva): return struct.pack('<i', target_rva - (CCR + section_off + 4))

# ---- unwind info -------------------------------------------------------------------------------
REG = {1: 3, 2: 12, 3: 13, 4: 14, 5: 15}   # compact unwind register number -> x64 register number
def codes(enc):
    mode = (enc >> 24) & 0xf; c = []
    if mode == 1:
        off, regs = (enc >> 16) & 0xff, enc & 0x7fff
        saved = []
        for i in range(5):
            r = (regs >> (3 * i)) & 7
            if r: saved.append((REG[r], off - i))         # register lives at rbp - 8*(off-i)
        fo = al(max([k for _, k in saved] or [0]), 2) // 2
        assert fo <= 15
        for r, k in saved: c += [(4 | r << 4) << 8, 2 * fo - k]
        c.append(3 << 8)
        if fo: c.append((2 | (2 * fo - 1) << 4) << 8)
        c.append((0 | 5 << 4) << 8)
        return c, 5 | fo << 4
    if mode == 4 or enc & 0x0fffffff == 0x02020000: return [(2 | 0 << 4) << 8], 0    # __clang_call_terminate: push rax, or one slot without a frame pointer
    raise ValueError(hex(enc))
XD_HANDLER = None
cache = {}
def xdata(enc, lsda):
    key = (enc & 0x0fffffff, lsda)
    if key in cache: return cache[key]
    c, fr = codes(enc); fl = 3 if lsda else 0
    while len(xd) % 4: xd.append(0)
    o = len(xd); xd.extend(struct.pack('<4B', 2 | fl << 3, 0, len(c), fr))
    for w in c: xd.extend(struct.pack('<H', w))
    if len(c) % 2: xd.extend(b'\0\0')
    if lsda: xd.extend(struct.pack('<II', 0xFFFFFFFF, lsda)); fixh.append(len(xd) - 8)
    cache[key] = o
    return o
fixh = []
uw = sorted(im.unwind()); starts = [u[0] for u in uw]

def landing_pad(fn, lsda, site):
    """landing pad covering call at `site` or None (reads the original LSDA)."""
    if not lsda: return None
    p = lsda; assert mem[p] == 0xff; p += 1
    if mem[p] != 0xff: _, p = uleb(mem, p + 1)
    else: p += 1
    cs = mem[p]; n, p = uleb(mem, p + 1); e = p + n
    while p < e:
        if cs == 1: s, p = uleb(mem, p); l, p = uleb(mem, p); lp, p = uleb(mem, p); a, p = uleb(mem, p)
        elif cs == 3: s, l, lp = struct.unpack_from('<3I', mem, p); p += 12; a, p = uleb(mem, p)
        else: raise ValueError(cs)
        if fn + s <= site < fn + s + l: return lp or None
    return None

fs = im.function_starts(); caves = 0; stubs = im.sec('__stubs')
valid_calls = set(fs) | set(range(stubs.va, stubs.va + stubs.size, 6))
covered = im.unwind_end
for i, (f, enc, lsda) in enumerate(uw):
    end = uw[i + 1][0] if i + 1 < len(uw) else covered
    pdata.append((f + DELTA, end + DELTA, xdata(enc, lsda + DELTA if lsda else 0)))
    site = end - 5
    if site > f and mem[site] == 0xE8 and i + 1 < len(uw):
        tgt = end + struct.unpack_from('<i', mem, site + 1)[0]
        if tgt not in valid_calls: continue                  # bytes inside another instruction that merely look like a call
        assert landing_pad(f, lsda, site) is None, hex(site)
        while len(ccr) % 16: ccr.append(0xCC)
        o = len(ccr); ccr.extend(b'\xE8' + rel(o + 1, tgt + DELTA) + b'\x0F\x0B\xCC')
        mem[site] = 0xE9; struct.pack_into('<i', mem, site + 1, CCR + o - (end + DELTA))
        pdata.append((CCR + o, CCR + o + 8, xdata(enc, 0))); caves += 1

# ---- header consumed by the runtime ---------------------------------------------------------------
strs = bytearray(); so = {}
def S(n):
    if n not in so: so[n] = len(strs); strs.extend(n.encode() + b'\0')
    return so[n]
ex = im.exports(); binds = im.binds(); bt = bytearray(); nb = 0
for a, sym, add, kind in binds:
    if sym == 'dyld_stub_binder': continue
    if a + DELTA in rset and sym in ex: continue           # weak symbol defined in this image: keep own copy
    bt.extend(struct.pack('<IIq', a + DELTA, S(sym), add)); nb += 1
et = b''.join(struct.pack('<II', S(n), a + DELTA) for n, a in sorted(ex.items()))
mi = im.sec('__mod_init_func')

while len(ccr) % 16: ccr.append(0xCC)
# DllMain(hinst, reason, reserved) -> ccr_image_main(hinst, reason, reserved, &header)
entry = len(ccr); ccr.extend(b'\x4C\x8D\x0D' + b'\0' * 4 + b'\xFF\x25' + b'\0' * 4)
while len(ccr) % 16: ccr.append(0xCC)
pers = len(ccr); ccr.extend(b'\xFF\x25' + b'\0' * 4)
# Route the HLSelectable/HLInputModule selection hooks and UI hooks through CcrRuntime.dll. Each site is a 5-byte call (E8) or
# post-epilogue tail-jump (E9), so .pdata unwind ranges remain unchanged. "entry" replaces a whole function from its first instruction.
# PATCHES are (place, original bytes, new bytes).
#  - SEGA's "Use of Data" page asks about a service that is gone, so Multiplayer opens without it: LegalPlugin.RunLegalFlowCoroutine
#    jumps to "access granted".
#  - While starting, 1.2.1 copies iCloud's values over the ones it is about to save. There is no iCloud here, so they are blank and the
#    save lost its story progress until the next save. Cloud.ModifySaveHandler now skips the copy and keeps the local values. 1.3.0 skips
#    blank values itself.
GAMES = {
    "1.2.1": ([
        (0x4983db, 0xe9, 0x77f590, b'ccr_is_object_selected'),
        (0x4904bc, 0xe9, 0x491170, b'ccr_selectable_pointer_enter'),
        (0x49046a, 0xe8, 0x491170, b'ccr_selectable_pointer_enter'),
        (0x49053c, 0xe9, 0x491170, b'ccr_selectable_pointer_exit'),
        (0x4904f4, 0xe8, 0x491170, b'ccr_selectable_pointer_exit'),
        (0x49051e, 0xe9, 0x491170, b'ccr_selectable_pointer_exit'),
        (0x77f474, 0xe9, 0x75ed20, b'ccr_set_selected_object'),
        (0x7615fe, 0xe9, 0x75ed20, b'ccr_set_selected_object'),   # pages choosing their first button
        (0x77f83c, 0xe8, 0x780e10, b'ccr_process_mouse_event'),
        (0x2c77d1, 0xe9, 0xb2cbe0, b'ccr_settings_back'),
        (0x2db22f, 0xe8, 0x2db5b0, b'ccr_lobby_show'),
        (0x2df861, 0xe9, 0x781590, b'ccr_lobby_share'),
    ], [
        (0x334be5, b'\x4c\x8d', b'\xeb\xd8'),                                             # LegalPlugin.RunLegalFlowCoroutine
        (0x60af94, b'\x49\x83\xc6\x10\x49\x89\x1e\xb0\x01', b'\xeb\x0b'),             # Cloud.ModifySaveHandler
    ]),
    "1.3.0": ([
        (0x684915, 0xe9, 0x726e90, b'ccr_is_object_selected'),
        (0x67c10c, 0xe9, 0x67d7d0, b'ccr_selectable_pointer_enter'),
        (0x67c0bb, 0xe8, 0x67d7d0, b'ccr_selectable_pointer_enter'),
        (0x67c18c, 0xe9, 0x67d7d0, b'ccr_selectable_pointer_exit'),
        (0x67c144, 0xe8, 0x67d7d0, b'ccr_selectable_pointer_exit'),
        (0x67c16e, 0xe9, 0x67d7d0, b'ccr_selectable_pointer_exit'),
        (0x726d67, 0xe9, 0x69d750, b'ccr_set_selected_object'),
        (0x6abfa9, 0xe9, 0x69d750, b'ccr_set_selected_object'),
        (0x7270d4, 0xe8, 0x7285c0, b'ccr_process_mouse_event'),
        (0x4092b7, 0xe9, 0x9eaf80, b'ccr_settings_back'),
        (0x6210d4, 0xe8, 0x822c30, b'ccr_lobby_show'),
        (0x625294, 0xe9, 0x5e3fb0, b'ccr_lobby_share'),
        (0x462f46, 0xe9, 0x2bc420, b'ccr_store_result'),          # GameRuntimeManager.OnGameResult -> MetagameManager.StoreGameResult
        (0x36ad40, "entry", None, b'ccr_hide_game_center'),       # GameCenterAccessPointWrapper.Awake
    ], [
        (0x262931, b'\x48\x8b\x70\x28', b'\xb0\x01\xeb\x31'),                           # LegalPlugin.RunLegalFlowCoroutine
    ]),
}
HOOKS, PATCHES = GAMES[sys.argv[3] if len(sys.argv) > 3 else "1.2.1"]
for site, old, new in PATCHES:
    if mem[site:site + len(old)] != old: raise ValueError(f"Unrecognized code at {site:#x}")
    mem[site:site + len(new)] = new
hook_thunks = []
hook_sym_index = {}
unique_hook_syms = []
for site, op, expected_tgt, sym_name in HOOKS:
    actual_tgt = site + 5 + struct.unpack_from('<i', mem, site + 1)[0]
    if op == "entry":
        if site not in valid_calls: raise ValueError(f"{site:#x} is not the start of a function")
        mem[site] = 0xe9
    elif mem[site] != op or actual_tgt != expected_tgt:
        raise ValueError(f"Unrecognized hook site {hex(site)} for {sym_name.decode()}: op={hex(mem[site])} tgt={hex(actual_tgt)}")
    if sym_name not in hook_sym_index:
        hook_sym_index[sym_name] = len(unique_hook_syms)
        unique_hook_syms.append(sym_name)
    thunk = len(ccr); ccr.extend(b'\xFF\x25' + b'\0' * 4)
    struct.pack_into('<i', mem, site + 1, CCR + thunk - (site + DELTA + 5))
    hook_thunks.append((thunk, hook_sym_index[sym_name]))

RD = al(CCR + len(ccr), 0x1000); rd = bytearray()
def put(b, a=8):
    while len(rd) % a: rd.append(0)
    o = len(rd); rd.extend(b); return RD + o
hdr = put(b'\0' * 64)
sr = put(bytes(strs)); br = put(bytes(bt)); er = put(et)
rd[0:44] = struct.pack('<11I', 0x31524343, DELTA, nb, br, sr, mi.va + DELTA, mi.size // 8, er, len(ex), data.va + DELTA, data.vs)
for o in fixh: struct.pack_into('<I', xd, o, CCR + pers)
xr = put(bytes(xd), 4)
# imports: CcrRuntime.dll!ccr_image_main, ccr_personality, and runtime hooks
n1 = put(b'\0\0ccr_image_main\0', 2); n2 = put(b'\0\0ccr_personality\0', 2); dn = put(b'CcrRuntime.dll\0', 2)
hook_names = [put(b'\0\0' + sym_name + b'\0', 2) for sym_name in unique_hook_syms]
import_entries = [n1, n2, *hook_names, 0]
imports = struct.pack(f'<{len(import_entries)}Q', *import_entries)
ilt = put(imports); iat = put(imports)
imp = put(struct.pack('<5I', ilt, 0, 0, dn, iat) + b'\0' * 20, 4)
struct.pack_into('<i', ccr, entry + 3, hdr - (CCR + entry + 7)); struct.pack_into('<i', ccr, entry + 9, iat - (CCR + entry + 13))
struct.pack_into('<i', ccr, pers + 2, iat + 8 - (CCR + pers + 6))
for thunk, sym_idx in hook_thunks:
    struct.pack_into('<i', ccr, thunk + 2, iat + (2 + sym_idx) * 8 - (CCR + thunk + 6))
# exports (forwarders)
names = sorted(n[1:] for n in ex if n.startswith('_il2cpp_'))
exo = al(len(rd), 16); exr = RD + exo; rd.extend(b'\0' * (exo - len(rd)))
n = len(names); body = bytearray(40 + n * 10); sp = bytearray(); base = exr + len(body)
def es(s): o = len(sp); sp.extend(s.encode() + b'\0'); return base + o
struct.pack_into('<IIHHIIIIIII', body, 0, 0, 0, 0, 0, es('GameAssembly.dll'), 1, n, n, exr + 40, exr + 40 + 4 * n, exr + 40 + 8 * n)
for i, nm in enumerate(names):
    struct.pack_into('<I', body, 40 + 4 * i, es('CcrRuntime.' + nm)); struct.pack_into('<I', body, 40 + 4 * n + 4 * i, es(nm)); struct.pack_into('<H', body, 40 + 8 * n + 2 * i, i)
rd.extend(body + sp); exs = len(body) + len(sp)

PD = al(RD + len(rd), 0x1000); pdata.sort()
for (a, b, _), (c, _, _) in zip(pdata, pdata[1:]): assert a < b <= c, (hex(a), hex(b), hex(c))
pd = b''.join(struct.pack('<III', a, b, xr + x) for a, b, x in pdata)
RL = al(PD + len(pd), 0x1000); rl = bytearray(); pg = collections.defaultdict(list)
for a in relocs: pg[a & ~0xfff].append(0xA000 | (a & 0xfff))
for p, l in sorted(pg.items()):
    if len(l) % 2: l.append(0)
    rl.extend(struct.pack('<II', p, 8 + 2 * len(l)) + struct.pack('<%dH' % len(l), *l))

secs = [(b'.mtext', DELTA, text.vs, bytes(mem[:text.fs]), 0x60000020), (b'.mdata', data.va + DELTA, data.vs, bytes(mem[data.va:data.va + data.fs]), 0xC0000040),
        (b'.ccr', CCR, len(ccr), bytes(ccr), 0x60000020), (b'.rdata', RD, len(rd), bytes(rd), 0x40000040), (b'.pdata', PD, len(pd), pd, 0x40000040), (b'.reloc', RL, len(rl), bytes(rl), 0x42000040)]
size = al(RL + len(rl), 0x1000); FA = 0x200; hsz = 0x400
dos = bytearray(0x80); dos[:2] = b'MZ'; struct.pack_into('<I', dos, 0x3c, 0x80)
coff = struct.pack('<HHIIIHH', 0x8664, len(secs), 0, 0, 0, 240, 0x2022)
dirs = [(0, 0)] * 16; dirs[0] = (exr, exs); dirs[1] = (imp, 40); dirs[3] = (PD, len(pd)); dirs[5] = (RL, len(rl)); dirs[12] = (iat, len(imports))
opt = struct.pack('<HBBIIIII', 0x20b, 14, 0, al(text.vs, FA), al(data.fs, FA), 0, CCR + entry, DELTA) + struct.pack('<QIIHHHHHHIIIIHHQQQQII', BASE, 0x1000, FA, 6, 0, 0, 0, 6, 0, 0, size, hsz, 0, 2, 0x160, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16) + b''.join(struct.pack('<II', *d) for d in dirs)
assert len(opt) == 240
sh = b''; fo = hsz; blob = b''
for nm, va, vs, b, ch in secs:
    fz = al(len(b), FA); sh += nm.ljust(8, b'\0') + struct.pack('<IIIIIIHHI', vs, va, fz, fo, 0, 0, 0, 0, ch); blob += b.ljust(fz, b'\0'); fo += fz
h = bytes(dos) + b'PE\0\0' + coff + opt + sh; assert len(h) <= hsz
open(out, 'wb').write(h.ljust(hsz, b'\0') + blob)
print('recompiled: %d functions, %d unwind records, %d exception tables, %d trampolines, %d relocations, %d binds, %d forwarded exports, %d bytes' % (len(fs), len(pdata), len(fixh), caves, len(relocs), nb, n, fo))
