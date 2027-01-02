"""Convert a Unity Shader object from the Metal platform (14) to Direct3D 11 (4)."""
import struct, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import msl2hlsl as M, dxc, blob as B, blob2020 as N
_cache = {}; _parsed = {}
STAGES = ('progVertex', 'progFragment', 'progGeometry', 'progHull', 'progDomain')

def program(src):
    if src not in _parsed: M.Program(src); _parsed[src] = {n: t for n, t in M.Program(src).varyings.items()}
    return _parsed[src]

def compile_one(src, link):
    k = (src, link)
    if k not in _cache:
        p = M.Program(src); h = p.hlsl(list(link)); code, msg = dxc.compile(h, 'vs_5_0' if p.vertex else 'ps_5_0')
        if code is None: raise M.Bad(msg[:300])
        n = lambda it: max(it, default=-1) + 1
        pre = bytes([1, n([v[2] for v in p.textures.values()] + list(p.srv.values())), n(v[2] for v in p.cbuffers.values()), n(list(p.samplers.values()) + list(p.shadow.values())), 0, 0])
        _cache[k] = (pre + code, p)
    return _cache[k]

def source(e):
    i = e['code'].find(b'#include'); return e['code'][i:].rstrip(b'\0').decode() if i >= 0 else None

def convert_shader(obj):
    import lz4.block
    t = obj.read_typetree(); name = t['m_ParsedForm']['m_Name']; notes = []
    if 4 in t['platforms']: return []
    if 14 not in t['platforms']: return ['no Metal programs: ' + name]
    i = t['platforms'].index(14); cb = bytes(t['compressedBlob'])
    new = isinstance(t['offsets'][i], list)                    # Unity 2020: several segments for each platform
    if new: es = N.parse_platform_blobs(cb, t['offsets'][i], t['compressedLengths'][i], t['decompressedLengths'][i])
    else: es = B.parse(lz4.block.decompress(cb[t['offsets'][i]:t['offsets'][i] + t['compressedLengths'][i]], uncompressed_size=t['decompressedLengths'][i]))
    src = [source(e) for e in es]; out = []; made = {}
    for ss in t['m_ParsedForm']['m_SubShaders']:
        for ps in ss['m_Passes']:
            names = {ix: n for n, ix in ps['m_NameIndices']}; link = {}; pair = [sp for k in STAGES[:2] for sp in ps[k]['m_SubPrograms']]
            if any(ps[k]['m_SubPrograms'] for k in STAGES[2:]): notes.append('geometry/tessellation stage dropped: ' + name)
            for sp in ps['progFragment']['m_SubPrograms']:
                if src[sp['m_BlobIndex']] is None: continue
                for n, ty in program(src[sp['m_BlobIndex']]).items():
                    b, w = M.width(ty); ob, ow = link.get(n, (b, 0)); assert ob == b, (name, n, ob, b); link[n] = (b, max(w, ow))
            lk = tuple((n, b + (str(w) if w > 1 else '')) for n, (b, w) in sorted(link.items()))
            for sp in pair:
                bi = sp['m_BlobIndex']; e = es[bi]
                if (bi, lk) not in made:
                    if src[bi] is None: raise M.Bad('%s: program %d has no source' % (name, bi))
                    try: code, p = compile_one(src[bi], lk)
                    except M.Bad as x: raise M.Bad('%s program %d: %s' % (name, bi, x))
                    made[bi, lk] = (len(out), p); vs = p.vertex
                    attr = lambda c: channel(p, c)
                    gs = [(g, p.cbsize.get(g, s + 15 & ~15) if g else s, [q[:6] + (p.moved.get((g, q[0]), q[6]),) for q in pr], st) for g, s, pr, st in e['groups']]
                    bs = [(n, ty, p.srv[n] if ty == 2 else ix, [p.shadow.get(n, ex[0]), ex[1]] if ty == 0 else ex) for n, ty, ix, ex in e['binds']]
                    out.append((dict if new else B.pack)(dict(e, type=16 if vs else 18, code=code, ch=[(s, attr(c)) for s, c in e['ch']], groups=gs, binds=bs)))
                sp['m_BlobIndex'], p = made[bi, lk]; sp['m_GpuProgramType'] = 16 if p.vertex else 18
                for c in sp['m_Channels']['m_Channels']: c['target'] = channel(p, c['target'])
                for c in sp.get('m_ConstantBuffers', ()):
                    g = names[c['m_NameIndex']]; c['m_Size'] = p.cbsize.get(g, c['m_Size'] + 15 & ~15)
                    for q in c['m_VectorParams']: q['m_Index'] = p.moved.get((g, names[q['m_NameIndex']]), q['m_Index'])
                for x in sp.get('m_TextureParams', ()): x['m_SamplerIndex'] = p.shadow.get(names[x['m_NameIndex']], x['m_SamplerIndex'])
                for x in sp.get('m_BufferParams', ()): x['m_Index'] = p.srv[names[x['m_NameIndex']]]
    if new:
        cb, off, cl, dl = N.build_platform_blobs(out)
        t.update(platforms=[4], offsets=[off], compressedLengths=[cl], decompressedLengths=[dl], compressedBlob=cb); obj.save_typetree(t); return notes
    b = B.build(out); c = lz4.block.compress(b, mode='high_compression', compression=9, store_size=False)
    t.update(platforms=[4], offsets=[0], compressedLengths=[len(c)], decompressedLengths=[len(b)], compressedBlob=c); obj.save_typetree(t); return notes

SEM = {'POSITION0': 0, 'NORMAL0': 1, 'TANGENT0': 2, 'COLOR0': 3, **{'TEXCOORD%d' % i: 5 + i for i in range(8)}}
def channel(p, target):
    """Metal vertex component (13 + attribute index) -> D3D component (by semantic)"""
    for ty, n, ix in p.inputs:
        if ix == target - 13: return SEM[n]
    raise M.Bad('channel %d' % target)

def convert_compute(obj): return ['compute shader not converted: ' + obj.read_typetree()['m_Name']]
