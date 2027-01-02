"""Collect every unique Metal program in the Mac data -> work/msl/{hash}.metal and print syntax statistics."""
import sys, os, struct, re, hashlib, collections, pickle
from concurrent.futures import ProcessPoolExecutor
R = os.getenv('CCR_APP', 'work/dmg/Chu Chu Rocket Universe.app/Contents') + '/Resources'
OUT = os.getenv('CCR_MSL', 'work/msl')
def job(p):
    import UnityPy, lz4.block
    out = []
    try: env = UnityPy.load(p)
    except Exception: return out
    for o in env.objects:
        if o.type.name not in ('Shader', 'ComputeShader'): continue
        t = o.read_typetree()
        if o.type.name == 'ComputeShader': out.append((os.path.basename(p), 'CS:' + t.get('m_Name', ''), None, 0, b'')); continue
        n = t['m_ParsedForm']['m_Name']; cb = bytes(t['compressedBlob'])
        for i, pl in enumerate(t['platforms']):
            if pl != 14: continue
            if isinstance(t['offsets'][i], list):
                import blob2020
                entries = blob2020.parse_platform_blobs(cb, t['offsets'][i], t['compressedLengths'][i], t['decompressedLengths'][i])
                out.extend((os.path.basename(p), n, k, e['type'], e['code']) for k, e in enumerate(entries))
                continue
            b = lz4.block.decompress(cb[t['offsets'][i]:t['offsets'][i] + t['compressedLengths'][i]], uncompressed_size=t['decompressedLengths'][i])
            for k in range(struct.unpack_from('<i', b, 0)[0]):
                q, l = struct.unpack_from('<ii', b, 4 + 8 * k); e = b[q:q+l]; ver, ty = struct.unpack_from('<ii', e, 0); x = 24
                nk, = struct.unpack_from('<i', e, x); x += 4
                for _ in range(nk): s, = struct.unpack_from('<i', e, x); x += 4 + (s + 3 & ~3)
                cl, = struct.unpack_from('<i', e, x); code = e[x+4:x+4+cl]; out.append((os.path.basename(p), n, k, ty, code))
    return out
if __name__ == '__main__':
    ps = [os.path.join(d, f) for d, _, fs in os.walk(R) for f in fs if ':' not in f and 'level_definitions' not in d and not f.endswith(('.resS', '.dat', '.bytes', '.icns'))]
    os.makedirs(OUT, exist_ok=True); u = {}; tot = 0; types = collections.Counter(); hd = collections.Counter()
    with ProcessPoolExecutor(14) as ex:
        for r in ex.map(job, sorted(ps, key=os.path.getsize, reverse=True)):
            for f, n, k, ty, c in r:
                if k is None: print('compute', f, n); continue
                tot += 1; types[ty] += 1; h = hashlib.md5(c).hexdigest()[:16]
                if h not in u: u[h] = (n, ty, c)
    print('programs', tot, 'unique', len(u), 'gpu types', types); st = collections.Counter(); calls = collections.Counter(); texs = collections.Counter(); attrs = collections.Counter()
    for h, (n, ty, c) in u.items():
        hd[c[:4].hex() + ' ' + c[4:8].hex()] += 1; i = c.find(b'#include'); s = c[i:].rstrip(b'\0').decode() if i >= 0 else ''
        if not s: print('no source', n, ty, len(c), c[:80]); continue
        open(os.path.join(OUT, h + '.metal'), 'w', newline='\n').write('// %s type %d\n' % (n, ty) + s)
        calls.update(re.findall(r'([A-Za-z_][\w:]*(?:<[^<>()]*>)?)\(', s)); texs.update(re.findall(r'(?:texture|depth|sampler)\w*(?:<[^>]*>)?', s)); attrs.update(re.sub(r'\d+', 'N', a) for a in re.findall(r'\[\[\s*(.*?)\s*\]\]', s)); st.update(re.findall(r'\.(sample\w*|gather\w*|read|write|get_\w+)\(', s))
    pickle.dump(u, open(OUT + '.pkl', 'wb'))
    print('headers', hd.most_common(8)); print('CALLS', [(a, b) for a, b in calls.most_common() if not re.match(r'sampler|_', a)][:150]); print('TEX', texs.most_common(60)); print('ATTR', attrs.most_common(80)); print('METHODS', st)
