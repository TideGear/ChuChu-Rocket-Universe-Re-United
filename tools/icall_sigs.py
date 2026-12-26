import json, re, collections
root = 'work'
raw = open(root + '/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib', 'rb').read()
cs = raw[0x14eebc0:0x14eebc0 + 0x40b7c]
names = sorted({s.decode('latin1') for s in cs.split(b'\0') if re.match(rb'^[\w.+/`<>]+::[\w.<>]+(\(.*\))?$', s)})
js = json.load(open(root + '/dump/script.json'))
by = collections.defaultdict(list)
for m in js['ScriptMethod']: by[m['Name']].append(m)
def parts(sig):
    ret, args = sig.split('(', 1)
    a = [p.strip() for p in args.rstrip(');').split(',')]
    return ret.rsplit(' ', 1)[0], [p.rsplit(' ', 1) for p in a]
miss, multi, res = [], [], {}
for n in names:
    q, _, args = n.partition('(')
    key = q.replace('::', '$$').replace('/', '.').replace('+', '.')
    c = by.get(key, [])
    want = [x for x in args.rstrip(')').split(',') if x]
    ok = []
    for m in c:
        r, p = parts(m['Signature'])
        p = [x for x in p if x[-1] not in ('__this', 'method')]
        if len(p) == len(want): ok.append((r, p, m))
    if not ok: miss.append((n, [m['Signature'] for m in c])); continue
    if len({m['TypeSignature'] for _, _, m in ok}) > 1: multi.append((n, [m['Signature'] for _, _, m in ok]))
    res[n] = dict(sig=ok[0][2]['Signature'], ts=ok[0][2]['TypeSignature'])
print('names', len(names), 'matched', len(res), 'missing', len(miss), 'ambiguous', len(multi))
for m in miss[:60]: print(' MISS', m)
for m in multi: print(' MULTI', m)
for n, v in res.items():
    r, p = parts(v['sig'])
    if r.endswith('_o') or any(x[0].endswith('_o') for x in p): print(' BYVAL', n, v['sig'][:250])
print(collections.Counter(p[0] for v in res.values() for p in parts(v['sig'])[1] if not p[0].endswith('*')).most_common(80))
print(collections.Counter(parts(v['sig'])[0] for v in res.values() if not parts(v['sig'])[0].endswith('*')).most_common(80))
