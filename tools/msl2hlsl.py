"""Translate one HLSLcc-generated Metal program to HLSL shader model 5.

MSL and HLSL agree on almost everything HLSLcc emits (vector types, swizzles, operators, control flow), so this
keeps each statement and rewrites only what differs: declarations, resources, constructors, samples and intrinsics.
"""
import re
SCALAR = {'float': 4, 'int': 4, 'uint': 4, 'half': 2, 'bool': 1}
RENAME = {'rint': 'round', 'fract': 'frac', 'mix': 'lerp', 'dfdx': 'ddx', 'dfdy': 'ddy', 'rsqrt': 'rsqrt', 'fma': 'FMA', 'as_type<float>': 'asfloat', 'as_type<int>': 'asint', 'as_type<uint>': 'asuint',
          'as_type<float2>': 'asfloat', 'as_type<float3>': 'asfloat', 'as_type<float4>': 'asfloat', 'as_type<uint2>': 'asuint', 'as_type<uint3>': 'asuint', 'as_type<uint4>': 'asuint', 'as_type<int2>': 'asint', 'as_type<int3>': 'asint', 'as_type<int4>': 'asint'}
VEC = re.compile(r'(?:float|half|int|uint|bool)[234]?$')
RESERVED = {'sample', 'texture', 'point', 'line', 'triangle', 'linear', 'precise', 'centroid', 'pass', 'technique', 'matrix', 'vector'}
class Bad(Exception): pass

def msl_type(t):
    m = re.match(r'(float|half|int|uint)([234]?)$', t); n = int(m[2] or 1); s = SCALAR[m[1]]
    return s * (4 if n == 3 else n), s * n            # alignment, used size (float3 takes 16 in an MSL struct)

def layout(members, structs):
    """[(type, name, array)] -> [(type, name, array, offset, stride)], size"""
    off = 0; out = []; al = 4
    for t, n, a in members:
        if t in structs: _, sz = structs[t][1]; st = sz; ali = 16
        else: ali, _ = msl_type(t); st = ali
        off = off + ali - 1 & ~(ali - 1); out.append((t, n, a, off, st)); off += st * (a or 1); al = max(al, ali)
    return out, off + al - 1 & ~(al - 1)

def close(s, i):
    """index of the bracket closing s[i]"""
    d = 0; o = s[i]; c = {'(': ')', '[': ']', '{': '}'}[o]
    for j in range(i, len(s)):
        if s[j] == o: d += 1
        elif s[j] == c:
            d -= 1
            if not d: return j
    raise Bad('unbalanced')

def split(s):
    out = []; d = 0; b = 0
    for i, c in enumerate(s):
        if c in '([{': d += 1
        elif c in ')]}': d -= 1
        elif c == ',' and not d: out.append(s[b:i].strip()); b = i + 1
    out.append(s[b:].strip()); return [x for x in out if x]

CALL = re.compile(r'(\.\s*)?(as_type<\w+>|\b[A-Za-z_]\w*)\s*\(')
class Expr:
    def __init__(s, tex): s.tex = tex; s.shadow = {}; s.inline = (); s.own = {}
    def conv(s, e):
        out = []; i = 0
        while True:
            m = CALL.search(e, i)
            if not m: out.append(e[i:]); return ''.join(out)
            j = close(e, m.end() - 1); inner = e[m.end():j]; f = m[2]
            if m[1]:                                    # method on a texture
                t = re.search(r'(\w+)$', e[i:m.start()])
                if not t: raise Bad('method ' + f)
                out.append(e[i:i + t.start()]); out.append(s.method(t[1], f, split(inner))); i = j + 1; continue
            out.append(e[i:m.start()]); i = j + 1
            if VEC.match(f):
                a = split(inner); out.append('((%s)(%s))' % (f, s.conv(a[0])) if len(a) == 1 else '%s(%s)' % (f, ', '.join(map(s.conv, a))))
            elif f == 'select': a = [s.conv(x) for x in split(inner)]; out.append('((%s) ? (%s) : (%s))' % (a[2], a[1], a[0]))
            elif f == 'discard_fragment': out.append('discard')
            elif f == 'bitFieldExtractU': out.append('BFE(' + ', '.join(map(s.conv, split(inner))) + ')')
            elif f in RENAME: out.append(RENAME[f] + '(' + ', '.join(map(s.conv, split(inner))) + ')')
            elif f in ('dot', 'clamp', 'max', 'min', 'abs', 'log2', 'exp2', 'sqrt', 'sin', 'cos', 'tan', 'floor', 'ceil', 'trunc', 'saturate', 'round', 'any', 'all', 'if', 'while', 'switch', 'exp', 'pow', 'sign', 'normalize', 'length', 'cross', 'atan2', 'acos', 'asin', 'atan', 'step'):
                out.append(f + '(' + ', '.join(map(s.conv, split(inner))) + ')')
            else: raise Bad('function ' + f)
    def method(s, t, f, a):
        if t not in s.tex: raise Bad('unknown texture ' + t)
        kind, dim, _ = s.tex[t]; sw = '.x' if kind == 'depth' else ''; opt = {}; pos = []
        for x in a[1:]:
            m = re.match(r'(level|bias|min_lod_clamp|gradient2d)\s*\(', x)
            if m: opt[m[1]] = s.conv(x[m.end():close(x, m.end() - 1)])
            else: pos.append(s.conv(x))
        if f == 'read': return '%s.Load(int3(%s, %s))' % (t, s.conv(a[0]), pos[0]) + sw if dim == '2d' else Bad('read')
        if dim == '2d_array' and f == 'sample': pos[0] = 'float3(%s, %s)' % (pos[0], pos.pop(1))
        S = a[0]
        if f == 'sample_compare':
            if opt.get('level') not in (None, '0.0'): raise Bad('compare level')
            s.shadow[t] = S; return '%s.SampleCmpLevelZero(cmp%s, %s)' % (t, t, ', '.join(pos))
        if f != 'sample' or 'gradient2d' in opt or 'min_lod_clamp' in opt: raise Bad('method ' + f)
        if S in s.inline: S = s.own[t] = 'own' + t
        off = ', ' + pos[1] if len(pos) > 1 else ''
        if 'level' in opt: r = '%s.SampleLevel(%s, %s, %s%s)' % (t, S, pos[0], opt['level'], off)
        elif 'bias' in opt: r = '%s.SampleBias(%s, %s, %s%s)' % (t, S, pos[0], opt['bias'], off)
        else: r = '%s.Sample(%s, %s%s)' % (t, S, pos[0], off)
        return r + sw

PRELUDE = '''#define FMA(a,b,c) ((a)*(b)+(c))
uint BFE1(uint w, uint o, uint s) { return w == 0 ? 0 : (w + o < 32 ? (s << (32 - (w + o))) >> (32 - w) : s >> o); }
uint BFE(uint w, uint o, uint s) { return BFE1(w, o, s); }
uint2 BFE(uint2 w, uint2 o, uint2 s) { return uint2(BFE1(w.x, o.x, s.x), BFE1(w.y, o.y, s.y)); }
uint3 BFE(uint3 w, uint3 o, uint3 s) { return uint3(BFE(w.xy, o.xy, s.xy), BFE1(w.z, o.z, s.z)); }
uint4 BFE(uint4 w, uint4 o, uint4 s) { return uint4(BFE(w.xy, o.xy, s.xy), BFE(w.zw, o.zw, s.zw)); }
'''
def width(t): m = re.match(r'(\w+?)([234]?)$', t); return m[1], int(m[2] or 1)

class Program:
    """Parsed Metal program.  varyings: name -> type (VS outputs or PS inputs)."""
    def __init__(p, src):
        p.src = src = re.sub(r'//[^\n]*', '', src); p.vertex = bool(re.search(r'\bvertex\s+Mtl_VertexOut', src))
        p.structs = {}; p.raw = {}
        for m in re.finditer(r'\bstruct\s+(\w+)\s*\{(.*?)\n\};', src, re.S):
            mem = []
            for d in m[2].split(';'):
                d = d.strip()
                if not d: continue
                x = re.match(r'(\w+)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*((?:\[\[.*?\]\]\s*)*)$', d, re.S)
                if not x: raise Bad('member ' + d)
                mem.append((x[1], x[2], int(x[3]) if x[3] else 0, re.findall(r'\[\[\s*(.*?)\s*\]\]', x[4])))
            p.raw[m[1]] = mem
        for n, mem in p.raw.items():
            if n.startswith('Mtl_'): continue
            p.structs[n] = (None, layout([x[:3] for x in mem], p.structs)); p.structs[n] = (mem, (p.structs[n][1][0], p.structs[n][1][1]))
        # structs hold (members, (layout, size)); layout() above needs [1] as (layout, size)
        p.imm = re.findall(r'^constant (float4 ImmCB_\w+\[\d+\]\s*=\s*\{.*?\});', src, re.S | re.M)
        m = re.search(r'\bxlatMtlMain\s*\(', src); j = close(src, m.end() - 1); p.args = split(re.sub(r'<(\w+),\s*(access::\w+)\s*>', r'<\1 \2>', src[m.end():j])); b = src.index('{', j); p.body = src[b + 1:close(src, b)]
        io = p.raw['Mtl_VertexOut'] if p.vertex else p.raw.get('Mtl_FragmentIn', [])
        p.varyings = {n: t for t, n, a, at in io if any(x.startswith('user(') for x in at)}
        p.samplers = {}; p.textures = {}; p.cbuffers = {}; p.sbuffers = {}; p.shadow = {}
    def hlsl(p, link, shadow_slot=None, srv_slot=None):
        """link: ordered [(name, type)] shared by both stages of the pass."""
        out = [PRELUDE]; ex = Expr(p.textures); instance = base = vertexid = fragcoord = False
        for a in p.args:
            m = re.search(r'\[\[\s*(\w+)\s*(?:\(\s*(\d+)\s*\))?\s*\]\]', a); at, ix = m[1], int(m[2]) if m[2] else None; d = a[:m.start()].strip()
            if at == 'stage_in': continue
            if at == 'sampler': p.samplers[re.search(r'(\w+)$', d)[1]] = ix
            elif at == 'texture':
                x = re.match(r'(texture|depth)(2d_array|2d|3d|cube)<(\w+) access::\w+>\s*(\w+)$', d)
                if not x: raise Bad('texture ' + d)
                p.textures[x[4]] = (x[1], x[2], ix)
            elif at == 'buffer':
                x = re.match(r'(?:const\s+)?(constant|device)\s+(\w+)\s*([&*])\s*(\w+)$', d)
                if not x: raise Bad('buffer ' + d)
                (p.sbuffers if x[1] == 'device' else p.cbuffers)[x[4]] = (x[2], x[3], ix)
            elif at == 'instance_id': instance = d.split()[-1]
            elif at == 'base_instance': base = d.split()[-1]  # D3D counts instances from 0 already
            elif at == 'vertex_id': vertexid = d.split()[-1]
            elif at == 'position': fragcoord = d.split()[-1]
            else: raise Bad('argument ' + a)
        used = set()
        def struct(n):
            if n in used: return
            mem, (lay, size) = p.structs[n]; used.add(n); s = []; at = 0; pad = 0
            for t, nm, arr, off, st in lay:
                if t in p.structs: struct(t)
                while at < off: k = min(4 - at // 4 % 4, (off - at) // 4); s.append('float%s pad%d;' % (k if k > 1 else '', pad)); pad += 1; at += 4 * k
                if arr and st % 16: raise Bad('array stride %d in struct %s' % (st, n))
                s.append('%s %s%s;' % (t, nm, '[%d]' % arr if arr else '')); at = off + (st * arr if arr else p.structs[t][1][1] if t in p.structs else msl_type(t)[1])
                if arr and t not in p.structs: at = off + st * (arr - 1) + msl_type(t)[1]
            while at < size: k = min(4 - at // 4 % 4, (size - at) // 4); s.append('float%s pad%d;' % (k if k > 1 else '', pad)); pad += 1; at += 4 * k
            out.append('struct %s { %s };\n' % (n, ' '.join(s)))
        subs = []; p.cbsize = {}; p.moved = {}
        for n, (ty, how, ix) in sorted(p.cbuffers.items(), key=lambda x: x[1][2]):
            mem, (lay, size) = p.structs[ty]
            if how == '*':                             # instancing array: Metal passes a bare pointer, D3D a buffer whose declared length is 2
                struct(ty); out.append('cbuffer %s : register(b%d) { %s arr_%s[2]; };\n' % (n, ix, ty, n)); subs.append((r'\b%s\s*\[' % n, 'arr_%s[' % n)); p.cbsize[n] = size * 2
            else:
                s = []; size = size + 15 & ~15
                for t, nm, arr, off, st in lay:
                    if t in p.structs: struct(t)
                    elif arr and st % 16: off = p.moved[n, nm] = size; size += 16 * arr
                    s.append('  %s %s__%s%s : packoffset(c%d%s);\n' % (t, n, nm, '[%d]' % arr if arr else '', off // 16, '' if off % 16 == 0 else '.' + 'xyzw'[off % 16 // 4]))
                out.append('cbuffer %s : register(b%d) {\n%s};\n' % (n, ix, ''.join(s))); subs.append((r'\b%s\s*\.\s*' % n, n + '__')); p.cbsize[n] = size
        taken = {v[2] for v in p.textures.values()}; p.srv = {}
        for n, (ty, how, ix) in p.sbuffers.items():
            mem, (lay, size) = p.structs[ty]; slot = next(i for i in range(127, 0, -1) if i not in taken) if srv_slot is None else srv_slot(n); taken.add(slot); p.srv[n] = slot
            if any(t != 'uint' for t, *_ in mem): raise Bad('structured buffer type')
            out.append('struct %s { %s };\nStructuredBuffer<%s> %s : register(t%d);\n' % (ty, ' '.join('uint %s%s;' % (x[1], '[%d]' % x[2] if x[2] else '') for x in mem), ty, n, slot))
        for x in p.imm: out.append('static const %s;\n' % x)
        body = re.sub(r'\b\w+\s*=\s*reinterpret_cast<.*?;\n', '\n', p.body)
        kinds = {'2d': 'Texture2D', '3d': 'Texture3D', 'cube': 'TextureCube', '2d_array': 'Texture2DArray'}
        code = []
        body = re.sub(r'\bMtl_\w+Out\s+output\s*;', '', body)
        body = re.sub(r'\bmtl_FragCoord\b', 'FRAGCOORD', body) if fragcoord else body
        inline = set(re.findall(r'constexpr sampler (\w+)\([^;]*\);', body)); body = re.sub(r'constexpr sampler \w+\([^;]*\);', '', body); ex.inline = inline
        # an implicit bool->number conversion, "bool4(...)" etc. are the same in both languages, so only calls need rewriting
        body = ex.conv(body)
        for a, b in subs: body = re.sub(a, b, body)
        body = re.sub(r'\bconst\s+constant\b|\bthread\b', '', body)
        for n, (kind, dim, ix) in p.textures.items(): out.append('%s %s : register(t%d);\n' % (kinds[dim], n, ix))
        for n, ix in p.samplers.items(): out.append('SamplerState %s : register(s%d);\n' % (n, ix))
        busy = set(p.samplers.values())
        for t in ex.shadow:
            slot = next(i for i in range(16) if i not in busy); busy.add(slot); p.shadow[t] = slot; out.append('SamplerComparisonState cmp%s : register(s%d);\n' % (t, slot))
        for t in ex.own:
            slot = next(i for i in range(16) if i not in busy); busy.add(slot); p.shadow[t] = slot; out.append('SamplerState own%s : register(s%d);\n' % (t, slot))
        lk = ''.join('  %s%s v_%s : %s;\n' % ('nointerpolation ' if width(t)[0] != 'float' else '', t, n, sem(n)) for n, t in link)
        out.append('struct Link {\n%s  float4 mtl_Position : SV_Position;\n};\n' % lk); lt = dict(link)
        if p.vertex:
            p.inputs = [(t, n, int(re.match(r'attribute\((\d+)\)', at[0])[1])) for t, n, a, at in p.raw.get('Mtl_VertexIn', [])]
            out.append('struct VIn {\n%s};\n' % ''.join('  %s %s : %s;\n' % (t, n, n) for t, n, _ in p.inputs))
            outs = [(t, n) for t, n, a, at in p.raw['Mtl_VertexOut']]
            out.append('struct VOut {\n%s};\n' % ''.join('  %s %s;\n' % x for x in outs))
            sig = (['VIn input'] if p.inputs else []) + (['uint %s : SV_InstanceID' % instance] if instance else []) + (['uint %s : SV_VertexID' % vertexid] if vertexid else [])
            out.append('VOut run(%s) {\nVOut output = (VOut)0;\n%s%s\n}\n' % (', '.join(x.split(' :')[0] for x in sig), 'uint %s = 0;\n' % base if base else '', body))
            asg = 'Link o = (Link)0; VOut r = run(%s); o.mtl_Position = r.mtl_Position;\n' % ', '.join(x.split(' :')[0].split()[-1] for x in sig)
            have = {n: t for t, n in outs}
            for n, t in link:
                if n not in have: continue
                (b, w), (hb, h) = width(t), width(have[n]); k = min(w, h)
                asg += 'o.v_%s%s = r.%s%s;\n' % (n, '' if w == 1 else '.' + 'xyzw'[:k], n, '' if h == 1 else '.' + 'xyzw'[:k])
            out.append('Link main(%s) {\n%sreturn o;\n}\n' % (', '.join(sig), asg))
        else:
            ins = [(t, n) for t, n, a, at in p.raw.get('Mtl_FragmentIn', []) if n in lt]; outs = []
            if len(ins) != len(p.raw.get('Mtl_FragmentIn', [])): raise Bad('fragment input without link')
            for t, n, a, at in p.raw['Mtl_FragmentOut']:
                m = re.match(r'color\(xlt_remap_o\[(\d+)\]\)', at[0]); outs.append((t, n, 'SV_Target' + m[1] if m else 'SV_Depth' if at[0] == 'depth(any)' else None))
                if not outs[-1][2]: raise Bad('fragment output ' + at[0])
            if ins: out.append('struct FIn {\n%s};\n' % ''.join('  %s %s;\n' % x for x in ins))
            out.append('struct FOut {\n%s};\n' % ''.join('  %s %s : %s;\n' % x for x in outs))
            asg = ''.join('input.%s = l.v_%s%s;\n' % (n, n, '' if width(t)[1] == 1 else '.' + 'xyzw'[:width(t)[1]]) if width(lt[n])[1] > 1 or width(t)[1] == 1 else 'input.%s = l.v_%s;\n' % (n, n) for t, n in ins)
            asg = ''.join('input.%s = l.v_%s%s;\n' % (n, n, '' if width(lt[n])[1] == 1 else '.' + 'xyzw'[:width(t)[1]]) for t, n in ins)
            out.append('FOut main(Link l) {\n%s%sFOut output = (FOut)0;\n%s\n}\n' % ('FIn input;\n' + asg if ins else '', 'float4 FRAGCOORD = float4(l.mtl_Position.xyz, 1.0 / l.mtl_Position.w);\n' if fragcoord else '', body))
        return ''.join(out)

def sem(n):
    m = re.match(r'(\w*?)(\d*)$', n); return ('INSTID' if m[1] == 'SV_InstanceID' else m[1]) + (m[2] or '0')
