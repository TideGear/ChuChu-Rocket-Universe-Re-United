import sys, struct, collections, bisect; sys.path.insert(0, 'tools')
from machlib import Image
im = Image('work/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib')
raw = im.raw
fs = im.function_starts(); uw = im.unwind(); rb = im.rebases(); bd = im.binds()
print('function starts', len(fs), 'unwind entries', len(uw), 'with lsda', sum(1 for u in uw if u[2]), 'rebases', len(rb), 'binds', len(bd), collections.Counter(b[3] for b in bd), 'data-in-code', len(im.data_in_code()))
print('modes', collections.Counter(((e >> 24) & 0xf) for _, e, _ in uw))
print('personality', [hex(x) for x in im.personalities], 'starts not in unwind', len(set(fs) - {u[0] for u in uw}), 'unwind not in starts', len({u[0] for u in uw} - set(fs)))
print('addends', collections.Counter((b[1], b[2]) for b in bd if b[2]))
print('weak', collections.Counter(b[1] for b in bd if b[3] == 'weak').most_common(12))
exp = im.exports(); print('exports', len(exp))
starts = sorted(u[0] for u in uw)
# noreturn tail calls whose return address is the next function
t = [s for s in im.secs if s.name in ('__text', 'il2cpp')]
bad = 0
for s in starts:
    if raw[s-5] == 0xE8:
        tgt = s + struct.unpack_from('<i', raw, s - 4)[0]
        if any(x.va <= tgt < x.va + x.size for x in im.secs if x.seg == '__TEXT'): bad += 1
print('functions preceded directly by a call', bad)
# pinvokes: callers of PlatformInvoke::Resolve
R = 0x268360; pi = {}
for s in t:
    b = raw[s.off:s.off + s.size]; i = b.find(b'\xe8')
    while i != -1 and i + 5 <= len(b):
        if s.va + i + 5 + struct.unpack_from('<i', b, i + 1)[0] == R:
            site = s.va + i; strs = []
            for k in range(site - 0x90, site):
                if raw[k] in (0x48, 0x4c) and raw[k+1] == 0x8d and raw[k+2] & 0xC7 == 5:
                    tg = k + 7 + struct.unpack_from('<i', raw, k + 3)[0]
                    if 0x14eebc0 <= tg < 0x14eebc0 + 0x40b7c: strs.append(raw[tg:raw.index(b'\0', tg)].decode('latin1'))
            f = starts[bisect.bisect_right(starts, site) - 1]
            pi.setdefault(tuple(strs[-2:]), []).append(f)
        i = b.find(b'\xe8', i + 1)
for k, v in sorted(pi.items()): print('PINVOKE', k, [hex(x) for x in v[:3]])
m = im.sec('__objc_methname'); print(raw[m.off:m.off+m.size].split(b'\0'))
