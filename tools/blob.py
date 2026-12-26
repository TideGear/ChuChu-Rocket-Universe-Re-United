"""Unity 2018.4 compiled-shader blob entries (version 201802150)."""
import struct
def _i(b, x): return struct.unpack_from('<i', b, x)[0]
def _s(b, x): l = _i(b, x); return b[x+4:x+4+l].decode(), x + 4 + (l + 3 & ~3)
def _ps(s): e = s.encode(); return struct.pack('<i', len(e)) + e + bytes(-len(e) % 4)
def _params(b, x):
    c = _i(b, x); x += 4; o = []
    for _ in range(c): n, x = _s(b, x); o.append((n,) + struct.unpack_from('<6i', b, x)); x += 24
    return o, x                                       # name, type, rows, cols, isMatrix, arraySize, offset
def _pp(ps): return struct.pack('<i', len(ps)) + b''.join(_ps(p[0]) + struct.pack('<6i', *p[1:]) for p in ps)
def entry(e):
    ver, ty, *st = struct.unpack_from('<6i', e, 0); assert ver == 201802150, ver; x = 24; n = _i(e, x); x += 4; kw = []
    for _ in range(n): s, x = _s(e, x); kw.append(s)
    l = _i(e, x); code = e[x+4:x+4+l]; x += 4 + (l + 3 & ~3); sm, nb = struct.unpack_from('<2i', e, x); x += 8
    ch = [struct.unpack_from('<2i', e, x + 8 * i) for i in range(nb)]; x += 8 * nb; ng = _i(e, x); x += 4; gs = []
    for _ in range(ng):
        nm, x = _s(e, x); size = _i(e, x); ps, x = _params(e, x + 4); ns = _i(e, x); x += 4; ss = []
        for _ in range(ns): sn, x = _s(e, x); a = struct.unpack_from('<3i', e, x); sp, x = _params(e, x + 12); ss.append((sn, *a, sp))
        gs.append((nm, size, ps, ss))
    nb = _i(e, x); x += 4; bs = []
    for _ in range(nb): nm, x = _s(e, x); t, ix = struct.unpack_from('<2i', e, x); k = 2 if t == 0 else 1; bs.append((nm, t, ix, list(struct.unpack_from('<%di' % k, e, x + 8)))); x += 8 + 4 * k
    assert x == len(e), (x, len(e)); return dict(type=ty, stats=st, kw=kw, code=code, smap=sm, ch=ch, groups=gs, binds=bs)
def pack(d):
    o = [struct.pack('<6i', 201802150, d['type'], *d['stats']), struct.pack('<i', len(d['kw']))] + [_ps(k) for k in d['kw']] + [struct.pack('<i', len(d['code'])), d['code'], bytes(-len(d['code']) % 4)]
    o.append(struct.pack('<2i', d['smap'], len(d['ch']))); o += [struct.pack('<2i', *c) for c in d['ch']]; o.append(struct.pack('<i', len(d['groups'])))
    for nm, size, ps, ss in d['groups']: o += [_ps(nm), struct.pack('<i', size), _pp(ps), struct.pack('<i', len(ss))] + [_ps(s[0]) + struct.pack('<3i', *s[1:4]) + _pp(s[4]) for s in ss]
    o.append(struct.pack('<i', len(d['binds'])))
    for nm, t, ix, ex in d['binds']: o.append(_ps(nm) + struct.pack('<2i', t, ix) + struct.pack('<%di' % len(ex), *ex))
    return b''.join(o)
def parse(b): return [entry(b[o:o+l]) for o, l in (struct.unpack_from('<2i', b, 4 + 8 * k) for k in range(_i(b, 0)))]
def build(es):
    x = 4 + 8 * len(es); toc = []
    for e in es: toc.append(struct.pack('<2i', x, len(e))); x += len(e)
    return struct.pack('<i', len(es)) + b''.join(toc) + b''.join(es)
