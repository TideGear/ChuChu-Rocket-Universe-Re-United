"""Enumerate icalls resolved by generated code + P/Invokes, with signatures from Il2CppDumper's script.json."""
import json, re, sys, struct, bisect, collections
root = sys.argv[1]
raw = open(root + '/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib', 'rb').read()
cs = raw[0x14eebc0:0x14eebc0 + 0x40b7c]
names = {}
off = 0
for s in cs.split(b'\0'):
    t = s.decode('latin1')
    if re.match(r'^[\w.+/`<>]+::[\w.<>]+(\(.*\))?$', t): names[0x14eebc0 + off] = t
    off += len(s) + 1
print('icall-like strings', len(names))
js = json.load(open(root + '/dump/script.json'))
print(js.keys())
meth = sorted((m['Address'], m['Name'], m['Signature'], m['TypeSignature']) for m in js['ScriptMethod'])
addrs = [m[0] for m in meth]
# xref strings
lo, hi = 0x2b2560, 0x2b2560 + 0x1047ac6
buf = raw[lo:hi]
refs = collections.defaultdict(list)
i = buf.find(b'\x8d')
while i != -1 and i + 6 <= len(buf):
    if (buf[i+1] & 0xC7) == 5:
        t = lo + i + 6 + struct.unpack_from('<i', buf, i + 2)[0]
        if t in names: refs[t].append(lo + i - 1)
    i = buf.find(b'\x8d', i + 1)
out = []
for a, n in names.items():
    for r in refs.get(a, []):
        k = bisect.bisect_right(addrs, r) - 1
        m = meth[k]
        out.append((n, m[1], m[2], m[3], r - m[0]))
seen = {}
for o in out: seen.setdefault(o[0], o)
print('resolved icalls with owner', len(seen), 'unreferenced', len([a for a in names if a not in refs]))
bad = 0
sigs = collections.Counter()
byval = []
for n, o in sorted(seen.items()):
    short = n.split('(')[0].replace('::', '$$').replace('/', '.')
    if short.split('$$')[-1] != o[1].split('$$')[-1]: bad += 1; print('  name mismatch', n, o[1])
    sigs[o[3]] += 1
    sig = o[2]
    ret, args = sig.split('(', 1)[0], sig.split('(', 1)[1]
    parts = [ret.rsplit(' ', 1)[0]] + [p.strip().rsplit(' ', 1)[0] for p in args.rstrip(');').split(',')]
    if any(p.endswith('_o') for p in parts): byval.append((n, sig))
print('mismatches', bad)
print('by-value structs', len(byval))
for b in byval: print('  ', b)
print(sigs.most_common(60))
json.dump({n: dict(owner=o[1], sig=o[2], ts=o[3]) for n, o in seen.items()}, open(root + '/icalls.json', 'w'), indent=0)
