"""Translate Unity 2020.3.12f1 HLSLcc Metal shaders (platform=14) to Android GLES3 GLSL (platform=9)."""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import msl2hlsl as M
import blob2020 as B

STAGES = ("progVertex", "progFragment", "progGeometry", "progHull", "progDomain")

TYPE_MAP = {
    "float": "float", "float2": "vec2", "float3": "vec3", "float4": "vec4",
    "half": "float", "half2": "vec2", "half3": "vec3", "half4": "vec4",
    "int": "int", "int2": "ivec2", "int3": "ivec3", "int4": "ivec4",
    "uint": "uint", "uint2": "uvec2", "uint3": "uvec3", "uint4": "uvec4",
    "bool": "bool", "bool2": "bvec2", "bool3": "bvec3", "bool4": "bvec4",
}

GLSL_RESERVED = {
    "input": "mtl_in",
    "output": "mtl_out",
    "sample": "mtl_sample",
    "flat": "mtl_flat",
    "centroid": "mtl_centroid",
    "filter": "mtl_filter",
    "active": "mtl_active",
    "smooth": "mtl_smooth",
    "precision": "mtl_precision",
    "attribute": "mtl_attr",
    "varying": "mtl_vary",
    "image": "mtl_image",
    "buffer": "mtl_buf",
}

RENAME_FN = {
    "rint": "roundEven",
    "rsqrt": "inversesqrt",
    "dfdx": "dFdx",
    "dfdy": "dFdy",
    "fma": "_fma",
    "atan2": "atan",
    "select": "_sel",
    "bitFieldExtractU": "_bfe",
    "as_type<float>": "_asfloat",
    "as_type<float2>": "_asfloat",
    "as_type<float3>": "_asfloat",
    "as_type<float4>": "_asfloat",
    "as_type<int>": "_asint",
    "as_type<int2>": "_asint",
    "as_type<int3>": "_asint",
    "as_type<int4>": "_asint",
    "as_type<uint>": "_asuint",
    "as_type<uint2>": "_asuint",
    "as_type<uint3>": "_asuint",
    "as_type<uint4>": "_asuint",
}

NATIVE_FN = {
    "dot", "clamp", "max", "min", "abs", "log2", "exp2", "sqrt", "sin", "cos", "tan",
    "floor", "ceil", "trunc", "round", "any", "all", "exp", "pow", "sign", "normalize",
    "length", "cross", "acos", "asin", "atan", "step", "mix", "fract",
    "if", "while", "switch", "for",
}

HELPERS = """#ifndef UNITY_SUPPORT_INDIRECT_BUFFERS
#define UNITY_SUPPORT_INDIRECT_BUFFERS 0
#endif
#define _fma(a,b,c) ((a)*(b)+(c))
float _sel(float a, float b, bool c) { return c ? b : a; }
vec2 _sel(vec2 a, vec2 b, bvec2 c) { return mix(a, b, c); }
vec3 _sel(vec3 a, vec3 b, bvec3 c) { return mix(a, b, c); }
vec4 _sel(vec4 a, vec4 b, bvec4 c) { return mix(a, b, c); }
int _sel(int a, int b, bool c) { return c ? b : a; }
ivec2 _sel(ivec2 a, ivec2 b, bvec2 c) { return ivec2(c.x ? b.x : a.x, c.y ? b.y : a.y); }
ivec3 _sel(ivec3 a, ivec3 b, bvec3 c) { return ivec3(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z); }
ivec4 _sel(ivec4 a, ivec4 b, bvec4 c) { return ivec4(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z, c.w ? b.w : a.w); }
uint _sel(uint a, uint b, bool c) { return c ? b : a; }
uvec2 _sel(uvec2 a, uvec2 b, bvec2 c) { return uvec2(c.x ? b.x : a.x, c.y ? b.y : a.y); }
uvec3 _sel(uvec3 a, uvec3 b, bvec3 c) { return uvec3(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z); }
uvec4 _sel(uvec4 a, uvec4 b, bvec4 c) { return uvec4(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z, c.w ? b.w : a.w); }
bool _sel(bool a, bool b, bool c) { return c ? b : a; }
bvec2 _sel(bvec2 a, bvec2 b, bvec2 c) { return bvec2(c.x ? b.x : a.x, c.y ? b.y : a.y); }
bvec3 _sel(bvec3 a, bvec3 b, bvec3 c) { return bvec3(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z); }
bvec4 _sel(bvec4 a, bvec4 b, bvec4 c) { return bvec4(c.x ? b.x : a.x, c.y ? b.y : a.y, c.z ? b.z : a.z, c.w ? b.w : a.w); }
float _asfloat(int x) { return intBitsToFloat(x); }
float _asfloat(uint x) { return uintBitsToFloat(x); }
float _asfloat(float x) { return x; }
vec2 _asfloat(ivec2 x) { return intBitsToFloat(x); }
vec2 _asfloat(uvec2 x) { return uintBitsToFloat(x); }
vec2 _asfloat(vec2 x) { return x; }
vec3 _asfloat(ivec3 x) { return intBitsToFloat(x); }
vec3 _asfloat(uvec3 x) { return uintBitsToFloat(x); }
vec3 _asfloat(vec3 x) { return x; }
vec4 _asfloat(ivec4 x) { return intBitsToFloat(x); }
vec4 _asfloat(uvec4 x) { return uintBitsToFloat(x); }
vec4 _asfloat(vec4 x) { return x; }
int _asint(float x) { return floatBitsToInt(x); }
int _asint(uint x) { return int(x); }
int _asint(int x) { return x; }
ivec2 _asint(vec2 x) { return floatBitsToInt(x); }
ivec2 _asint(uvec2 x) { return ivec2(x); }
ivec2 _asint(ivec2 x) { return x; }
ivec3 _asint(vec3 x) { return floatBitsToInt(x); }
ivec3 _asint(uvec3 x) { return ivec3(x); }
ivec3 _asint(ivec3 x) { return x; }
ivec4 _asint(vec4 x) { return floatBitsToInt(x); }
ivec4 _asint(uvec4 x) { return ivec4(x); }
ivec4 _asint(ivec4 x) { return x; }
uint _asuint(float x) { return floatBitsToUint(x); }
uint _asuint(int x) { return uint(x); }
uint _asuint(uint x) { return x; }
uvec2 _asuint(vec2 x) { return floatBitsToUint(x); }
uvec2 _asuint(ivec2 x) { return uvec2(x); }
uvec2 _asuint(uvec2 x) { return x; }
uvec3 _asuint(vec3 x) { return floatBitsToUint(x); }
uvec3 _asuint(ivec3 x) { return uvec3(x); }
uvec3 _asuint(uvec3 x) { return x; }
uvec4 _asuint(vec4 x) { return floatBitsToUint(x); }
uvec4 _asuint(ivec4 x) { return uvec4(x); }
uvec4 _asuint(uvec4 x) { return x; }
uint _bfe1(uint w, uint o, uint s) { return w == 0u ? 0u : (w + o < 32u ? (s << (32u - (w + o))) >> (32u - w) : s >> o); }
uint _bfe(uint w, uint o, uint s) { return _bfe1(w, o, s); }
uvec2 _bfe(uvec2 w, uvec2 o, uvec2 s) { return uvec2(_bfe1(w.x, o.x, s.x), _bfe1(w.y, o.y, s.y)); }
uvec3 _bfe(uvec3 w, uvec3 o, uvec3 s) { return uvec3(_bfe(w.xy, o.xy, s.xy), _bfe1(w.z, o.z, s.z)); }
uvec4 _bfe(uvec4 w, uvec4 o, uvec4 s) { return uvec4(_bfe(w.xy, o.xy, s.xy), _bfe(w.zw, o.zw, s.zw)); }
"""

CALL_RE = re.compile(r"(\.\s*)?(as_type<\w+>|\b[A-Za-z_]\w*)\s*\(")
TYPE_TOK_RE = re.compile(r"\b(float[234]?|half[234]?|int[234]?|uint[234]?|bool[234]?)\b")


def gtype(t: str) -> str:
    return TYPE_MAP.get(t, t)


def gtype_decl(t: str, is_frag: bool) -> str:
    if not is_frag:
        return TYPE_MAP.get(t, t)
    if t.startswith("float"):
        return "highp " + TYPE_MAP[t]
    if t.startswith("half"):
        return "mediump " + TYPE_MAP[t]
    return TYPE_MAP.get(t, t)


def _undo_metal_uv_flip(body: str) -> str:
    # Undo baked Metal #if UNITY_UV_STARTS_AT_TOP fullscreen-triangle UV flips for GLES3.
    body = re.sub(
        r"fma\(\s*(u_xlat\d+\.xy)\s*,\s*float2\(\s*0\.5\s*,\s*-0\.5\s*\)\s*,\s*float2\(\s*0\.0\s*,\s*1\.0\s*\)\s*\)",
        r"fma(\1, float2(0.5, 0.5), float2(0.0, 0.0))",
        body,
    )
    body = re.sub(
        r"fma\(\s*(input\.POSITION0\.xy)\s*,\s*float2\(\s*0\.5\s*,\s*-0\.5\s*\)\s*,\s*float2\(\s*0\.5\s*,\s*0\.5\s*\)\s*\)",
        r"fma(\1, float2(0.5, 0.5), float2(0.5, 0.5))",
        body,
    )
    body = re.sub(
        r"fma\(\s*(input\.TEXCOORD0\.xy)\s*,\s*float2\(\s*1\.0\s*,\s*-1\.0\s*\)\s*,\s*float2\(\s*0\.0\s*,\s*1\.0\s*\)\s*\)",
        r"\1",
        body,
    )
    body = re.sub(
        r"fma\(\s*(u_xlat\d+)\s*,\s*float4\(\s*0\.5\s*,\s*-0\.5\s*,\s*0\.5\s*,\s*-0\.5\s*\)\s*,\s*float4\(\s*0\.0\s*,\s*1\.0\s*,\s*0\.0\s*,\s*1\.0\s*\)\s*\)",
        r"fma(\1, float4(0.5, 0.5, 0.5, 0.5), float4(0.0, 0.0, 0.0, 0.0))",
        body,
    )
    return body


def is_int_type(t: str) -> bool:
    return M.width(t)[0] in ("int", "uint")


def _rename_var_tokens(code: str) -> str:
    def repl(m):
        w = m.group(0)
        return GLSL_RESERVED.get(w, w)
    return re.sub(r"\b(?:" + "|".join(GLSL_RESERVED) + r")\b", repl, code)


class GlslExpr:
    def __init__(self, tex: dict, shadow_used: set, regular_used: set):
        self.tex = tex
        self.shadow_used = shadow_used
        self.regular_used = regular_used

    def conv(self, e: str) -> str:
        out = []
        i = 0
        while True:
            m = CALL_RE.search(e, i)
            if not m:
                out.append(e[i:])
                return "".join(out)
            j = M.close(e, m.end() - 1)
            inner = e[m.end() : j]
            f = m[2]
            if m[1]:
                t = re.search(r"(\w+)$", e[i : m.start()])
                if not t:
                    raise M.Bad("method " + f)
                out.append(e[i : i + t.start()])
                out.append(self.method(t[1], f, M.split(inner)))
                i = j + 1
                continue
            out.append(e[i : m.start()])
            i = j + 1
            if f in TYPE_MAP:
                args = [self.conv(a) for a in M.split(inner)]
                out.append(f"{TYPE_MAP[f]}({', '.join(args)})")
            elif f == "saturate":
                out.append(f"clamp(({self.conv(inner)}), 0.0, 1.0)")
            elif f == "discard_fragment":
                out.append("discard")
            elif f in RENAME_FN:
                args = [self.conv(a) for a in M.split(inner)]
                out.append(f"{RENAME_FN[f]}({', '.join(args)})")
            elif f in NATIVE_FN:
                args = [self.conv(a) for a in M.split(inner)]
                out.append(f"{f}({', '.join(args)})")
            else:
                raise M.Bad("function " + f)

    def method(self, t: str, f: str, a: list[str]) -> str:
        if t not in self.tex:
            raise M.Bad("unknown texture " + t)
        kind, dim, _, _ = self.tex[t]
        opt = {}
        pos = []
        for x in a[1:]:
            mm = re.match(r"(level|bias|min_lod_clamp|gradient2d)\s*\(", x)
            if mm:
                opt[mm[1]] = self.conv(x[mm.end() : M.close(x, mm.end() - 1)])
            else:
                pos.append(self.conv(x))
        if f == "read":
            self.regular_used.add(t)
            coord = self.conv(a[0])
            lod = pos[0] if pos else "0"
            if dim == "2d":
                r = f"texelFetch({t}, ivec2({coord}), int({lod}))"
            elif dim == "3d":
                r = f"texelFetch({t}, ivec3({coord}), int({lod}))"
            else:
                raise M.Bad("read dim " + dim)
            return r + (".x" if kind == "depth" else "")
        if f == "sample_compare":
            self.shadow_used.add(t)
            sname = t + "_cmp" if t in self.regular_used else t
            if dim == "2d":
                return f"texture({sname}, vec3({pos[0]}, {pos[1]}))"
            if dim == "cube":
                return f"texture({sname}, vec4({pos[0]}, {pos[1]}))"
            raise M.Bad("sample_compare dim " + dim)
        if f != "sample":
            raise M.Bad("texture method " + f)
        self.regular_used.add(t)
        if dim == "2d_array":
            uv = f"vec3({pos[0]}, float({pos.pop(1)}))"
        else:
            uv = pos[0]
        off = pos[1] if len(pos) > 1 else None
        if "level" in opt:
            r = f"textureLod({t}, {uv}, {opt['level']})"
        elif "bias" in opt:
            r = f"texture({t}, {uv}, {opt['bias']})"
        elif off is not None:
            r = f"textureOffset({t}, {uv}, {off})"
        else:
            r = f"texture({t}, {uv})"
        return r + (".x" if kind == "depth" else "")


def _parse_args(p: M.Program):
    samplers = {}
    textures = {}
    cbuffers = {}
    sbuffers = {}
    instance = vertexid = fragcoord = base_instance = None
    for a in p.args:
        m = re.search(r"\[\[\s*(\w+)\s*(?:\(\s*(\d+)\s*\))?\s*\]\]", a)
        at, ix = m[1], int(m[2]) if m[2] else None
        d = a[: m.start()].strip()
        if at == "stage_in":
            continue
        if at == "sampler":
            samplers[re.search(r"(\w+)$", d)[1]] = ix
        elif at == "texture":
            x = re.match(r"(texture|depth)(2d_array|2d|3d|cube)<(\w+) access::\w+>\s*(\w+)$", d)
            if not x:
                raise M.Bad("texture " + d)
            textures[x[4]] = (x[1], x[2], ix, x[3])
        elif at == "buffer":
            x = re.match(r"(?:const\s+)?(constant|device)\s+(\w+)\s*([&*])\s*(\w+)$", d)
            if not x:
                raise M.Bad("buffer " + d)
            (sbuffers if x[1] == "device" else cbuffers)[x[4]] = (x[2], x[3], ix)
        elif at == "instance_id":
            instance = d.split()[-1]
        elif at == "base_instance":
            base_instance = d.split()[-1]
        elif at == "vertex_id":
            vertexid = d.split()[-1]
        elif at == "position":
            fragcoord = d.split()[-1]
        else:
            raise M.Bad("argument " + a)
    return samplers, textures, cbuffers, sbuffers, instance, vertexid, fragcoord, base_instance


def _conv_body_types(body: str, is_frag: bool = False) -> str:
    # Rewrite local declarations & casts using GLSL type names, leaving function calls already converted.
    if is_frag:
        body = re.sub(
            r"^(\s*)(float[234]?|half[234]?)(\s+[A-Za-z_]\w*)",
            lambda m: f"{m[1]}{gtype_decl(m[2], True)}{m[3]}",
            body,
            flags=re.M,
        )
    return TYPE_TOK_RE.sub(lambda m: TYPE_MAP.get(m[1], m[1]), body)


def _fix_vec_cmp(line: str, bvec_vars: set[str]) -> str:
    cmp_fn = {
        ">=": "greaterThanEqual",
        "<=": "lessThanEqual",
        "==": "equal",
        "!=": "notEqual",
        "<": "lessThan",
        ">": "greaterThan",
    }

    def split_top_cmp(expr: str):
        d = 0
        idx = 0
        while idx < len(expr):
            ch = expr[idx]
            if ch == "(":
                d += 1
            elif ch == ")":
                d -= 1
            elif d == 0:
                if expr.startswith("<<", idx) or expr.startswith(">>", idx):
                    idx += 2
                    continue
                for op in (">=", "<=", "==", "!=", "<", ">"):
                    if expr.startswith(op, idx):
                        return expr[:idx].strip(), op, expr[idx + len(op) :].strip()
            idx += 1
        return None

    # 1. Wrap uvecN((a op b)) -> uvecN(cmpFn(a, b))
    out = []
    pos = 0
    for m in re.finditer(r"\buvec([234])\s*\(\s*\(", line):
        out.append(line[pos : m.start()])
        w = m.group(1)
        open_inner = m.end() - 1
        try:
            close_inner = M.close(line, open_inner)
        except M.Bad:
            out.append(m.group(0))
            pos = m.end()
            continue
        inner = line[open_inner + 1 : close_inner]
        sp = split_top_cmp(inner)
        if sp:
            a, op, b = sp
            out.append(f"uvec{w}({cmp_fn[op]}({a}, {b})")
            pos = close_inner + 1
        else:
            out.append(m.group(0))
            pos = m.end()
    out.append(line[pos:])
    line = "".join(out)

    # 2. Wrap bvecN var assignment: `u_xlatb1 = (a op b);` or `u_xlatb0.xy = (a op b);`
    m = re.match(r"^(\s*)([A-Za-z_]\w*)(\.[xyzw]{1,4})?\s*=\s*(.+);\s*$", line)
    if m:
        ind, var, sw, rhs = m.groups()
        is_vec_bool = (var in bvec_vars) and (sw is None or len(sw) >= 3)
        if is_vec_bool:
            r = rhs.strip()
            while r.startswith("(") and M.close(r, 0) == len(r) - 1:
                r = r[1:-1].strip()
            sp = split_top_cmp(r)
            if sp:
                a, op, b = sp
                return f"{ind}{var}{sw or ''} = {cmp_fn[op]}({a}, {b});"
    return line


def _fix_int_literals_and_consts(code: str) -> str:
    # Strip Metal `constant ` qualifier on ImmCB arrays and Metal half-float literal suffixes (1.0h -> 1.0).
    code = re.sub(r"\bconst\s+constant\b|\bthread\b", "", code)
    code = re.sub(r"(?<![A-Za-z0-9_])(\d+(?:\.\d*)?(?:[eE][+-]?\d+)?|\.\d+(?:[eE][+-]?\d+)?)[hH]\b", r"\1", code)

    # Convert `{ ... }` array initializers into GLSL ES 3.00 constructor arrays `T[N]( ... )`.
    def fix_imm(m):
        ty, name, n, vals = m.groups()
        g = gtype(ty)
        return f"const highp {g} {name}[{n}] = {g}[{n}]({vals});"
    code = re.sub(
        r"(?:const\s+)?\b(vec[234]?|ivec[234]?|uvec[234]?|bvec[234]?|float[234]?|int[234]?|uint[234]?|bool[234]?)\s+(\w+)\[(\d+)\]\s*=\s*\{(.*?)\};",
        fix_imm,
        code,
        flags=re.S,
    )

    # Fix Metal `mtl_BaseInstance = 0;` -> `0u;` and `mtl_out.mtl_Layer = int(expr);` -> `uint(expr);`
    code = re.sub(r"\b(mtl_BaseInstance\s*=\s*)0\b", r"\g<1>0u", code)
    code = re.sub(r"\b((?:output|mtl_out)\.mtl_Layer\s*=\s*)int\((uint\([^;]+\))\)", r"\1\2", code)

    # Track local bvec2/3/4 variable names so unswizzled vector comparisons get converted.
    bvec_vars = set(re.findall(r"\bbvec[234]\s+(\w+)\s*[;=]", code))
    return "\n".join(_fix_vec_cmp(ln, bvec_vars) for ln in code.splitlines())


def translate_stage(
    src: str,
    link: list[tuple[str, str]],
    use_310: bool,
    shader_name: str = "",
    frag_varyings: dict[str, str] | None = None,
) -> tuple[str, dict]:
    p = M.Program(src)
    is_frag = not p.vertex
    samplers, textures, cbuffers, sbuffers, instance, vertexid, fragcoord, base_instance = _parse_args(p)
    ver = "#version 310 es\n" if use_310 else "#version 300 es\n"
    decls = [ver]
    decls.append("precision highp float;\nprecision highp int;\n")
    decls.append(HELPERS)

    # Pre-clean body & convert expressions
    body = re.sub(r"\b\w+\s*=\s*reinterpret_cast<.*?;\n", "\n", p.body)
    body = re.sub(r"\bconstexpr sampler \w+\([^;]*\);", "", body)
    body = re.sub(r"\bMtl_\w+Out\s+output\s*;", "", body)
    body = re.sub(r"\bMtl_\w+In\s+input\s*;", "", body)
    if p.vertex and shader_name.startswith("Hidden/PostProcessing/"):
        body = _undo_metal_uv_flip(body)
    if fragcoord:
        body = re.sub(r"\bmtl_FragCoord\b", "FRAGCOORD", body)

    shadow_used: set[str] = set()
    regular_used: set[str] = set()
    ex = GlslExpr(textures, shadow_used, regular_used)
    # Run method scan first on raw body so regular_used/shadow_used are populated cleanly
    # Handle same texture used with both sample and sample_compare
    body_conv = ex.conv(body)
    if shadow_used & regular_used:
        # Re-run so shadow calls get _cmp suffix cleanly
        shadow_used2: set[str] = set()
        ex2 = GlslExpr(textures, shadow_used2, set(regular_used))
        body_conv = ex2.conv(body)
        both = shadow_used2 & regular_used
    else:
        both = set()

    # Emit structs used by named CBuffers or SSBOs
    emitted_structs = set()
    def emit_struct(n: str):
        if n in emitted_structs or n not in p.structs:
            return
        mem, (lay, _size) = p.structs[n]
        for t, _nm, _arr, _off, _st in lay:
            if t in p.structs:
                emit_struct(t)
        emitted_structs.add(n)
        fields = " ".join(f"{gtype(t)} {nm}{f'[{arr}]' if arr else ''};" for t, nm, arr, _o, _s in lay)
        decls.append(f"struct {n} {{ {fields} }};\n")

    subs = []
    # Globals (VGlobals / FGlobals) -> top-level plain uniforms (matches Unity GLES3)
    # Named CBuffers -> layout(std140) uniform <cb_name>
    # Always emit highp for uniforms & UBO structs so VS and FS never disagree (L0001).
    for n, (ty, how, ix) in sorted(cbuffers.items(), key=lambda x: x[1][2]):
        mem, (lay, _size) = p.structs[ty]
        if n in ("VGlobals", "FGlobals") and how == "&":
            for t, nm, arr, _o, _s in lay:
                if t in p.structs:
                    emit_struct(t)
                decls.append(f"uniform {gtype(t)} {nm}{f'[{arr}]' if arr else ''};\n")
            subs.append((rf"\b{n}\s*\.\s*", ""))
        elif how == "*":
            emit_struct(ty)
            decls.append(f"layout(std140) uniform {n} {{\n  {ty} arr_{n}[2];\n}};\n")
            subs.append((rf"\b{n}\s*\[", f"arr_{n}["))
        else:
            for t, _nm, _arr, _o, _s in lay:
                if t in p.structs:
                    emit_struct(t)
            members = "".join(f"  {gtype(t)} {nm}{f'[{arr}]' if arr else ''};\n" for t, nm, arr, _o, _s in lay)
            decls.append(f"layout(std140) uniform {n} {{\n{members}}};\n")
            subs.append((rf"\b{n}\s*\.\s*", ""))

    # Structured buffers (device) -> GLSL ES 3.10 SSBO
    sbuf_idx = 0
    for n, (ty, _how, _ix) in sbuffers.items():
        mem, (_lay, _size) = p.structs[ty]
        emit_struct(ty)
        decls.append(f"layout(std430, binding = {sbuf_idx}) readonly buffer buf_{n} {{\n  {ty} {n}[];\n}};\n")
        sbuf_idx += 1

    # Immediate constant arrays (append ';' BEFORE _fix_int_literals_and_consts so array regex matches!)
    for x in p.imm:
        decls.append(_fix_int_literals_and_consts(_conv_body_types(x, False) + ";") + "\n")

    # Samplers / textures
    dim_to_glsl = {
        "2d": "sampler2D",
        "3d": "sampler3D",
        "cube": "samplerCube",
        "2d_array": "sampler2DArray",
    }
    sdim_to_glsl = {
        "2d": "sampler2DShadow",
        "cube": "samplerCubeShadow",
    }
    for n, (kind, dim, _ix, elem_type) in sorted(textures.items(), key=lambda x: x[1][2]):
        sprec = "mediump" if (is_frag and elem_type == "half" and kind != "depth") else "highp"
        if n in both:
            decls.append(f"uniform {sprec} {dim_to_glsl[dim]} {n};\n")
            decls.append(f"uniform highp {sdim_to_glsl[dim]} {n}_cmp;\n")
        elif n in shadow_used:
            decls.append(f"uniform highp {sdim_to_glsl[dim]} {n};\n")
        else:
            decls.append(f"uniform {sprec} {dim_to_glsl[dim]} {n};\n")

    # Rewrite cbuffer accesses and convert Metal types & reserved words
    for pat, repl in subs:
        body_conv = re.sub(pat, repl, body_conv)
    body_conv = _fix_int_literals_and_consts(_conv_body_types(body_conv, is_frag))
    body_conv = _rename_var_tokens(body_conv)
    # Fix Metal `struct Foo` refs already emitted; remove `const` inside local var if needed? OK in GLSL.
    # Fix integer vector shift/bit-ops/ternary inside body if any
    # Fix `return mtl_out;` inside main()
    body_conv = re.sub(r"\breturn\s+mtl_out\s*;", "", body_conv)
    # Fix `mtl_in.foo` / `mtl_out.foo` with renamed reserved field names? Usually none.

    lt = dict(link)
    if p.vertex:
        inputs = [(t, n, int(re.match(r"attribute\((\d+)\)", at[0])[1])) for t, n, _a, at in p.raw.get("Mtl_VertexIn", [])]
        for t, n, _ix in inputs:
            decls.append(f"in highp {gtype(t)} in_{n};\n")
        outs = [(t, n) for t, n, _a, _at in p.raw["Mtl_VertexOut"]]
        have = {n: t for t, n in outs}
        for n, t in link:
            qual = "flat out" if is_int_type(t) else "out"
            decls.append(f"{qual} highp {gtype(t)} vs_{n};\n")
        if inputs:
            decls.append("struct VIn { " + " ".join(f"{gtype(t)} {n};" for t, n, _ix in inputs) + " };\n")
        decls.append("struct VOut { " + " ".join(f"{gtype(t)} {n};" for t, n in outs) + " };\n")
        decls.append("void main() {\n")
        if inputs:
            decls.append("  VIn mtl_in;\n")
            for t, n, _ix in inputs:
                decls.append(f"  mtl_in.{n} = in_{n};\n")
        if instance:
            decls.append(f"  uint {instance} = uint(gl_InstanceID);\n")
        if base_instance:
            decls.append(f"  uint {base_instance} = 0u;\n")
        if vertexid:
            decls.append(f"  uint {vertexid} = uint(gl_VertexID);\n")
        decls.append("  VOut mtl_out;\n")
        decls.append(body_conv + "\n")
        decls.append("  gl_Position = mtl_out.mtl_Position;\n")
        for n, t in link:
            if n not in have:
                continue
            (_b, w), (_hb, h) = M.width(t), M.width(have[n])
            k = min(w, h)
            lhs_sw = "" if w == 1 else "." + "xyzw"[:k]
            rhs_sw = "" if h == 1 else "." + "xyzw"[:k]
            decls.append(f"  vs_{n}{lhs_sw} = mtl_out.{n}{rhs_sw};\n")
        decls.append("}\n")
    else:
        ins = [(t, n) for t, n, _a, _at in p.raw.get("Mtl_FragmentIn", []) if n in lt]
        for n, t in link:
            if is_int_type(t):
                decls.append(f"flat in highp {gtype(t)} vs_{n};\n")
            else:
                ft = frag_varyings.get(n, t) if frag_varyings else t
                decls.append(f"in {gtype_decl(ft, True)} vs_{n};\n")
        outs = []
        for t, n, _a, at in p.raw["Mtl_FragmentOut"]:
            mm = re.match(r"color\(xlt_remap_o\[(\d+)\]\)", at[0])
            if mm:
                outs.append((t, n, f"SV_Target{mm[1]}"))
                decls.append(f"layout(location = {mm[1]}) out {gtype_decl(t, True)} SV_Target{mm[1]};\n")
            elif at[0] == "depth(any)":
                outs.append((t, n, "gl_FragDepth"))
            else:
                raise M.Bad("fragment output " + at[0])
        if ins:
            decls.append("struct FIn { " + " ".join(f"{gtype_decl(t, True)} {n};" for t, n in ins) + " };\n")
        decls.append("struct FOut { " + " ".join(f"{gtype_decl(t, True)} {n};" for t, n, _d in outs) + " };\n")
        decls.append("void main() {\n")
        if ins:
            decls.append("  FIn mtl_in;\n")
            for t, n in ins:
                w = M.width(t)[1]
                lw = M.width(lt[n])[1]
                sw = "" if lw == 1 else "." + "xyzw"[: min(w, lw)]
                decls.append(f"  mtl_in.{n} = vs_{n}{sw};\n")
        if fragcoord:
            decls.append("  highp vec4 FRAGCOORD = vec4(gl_FragCoord.xyz, gl_FragCoord.w);\n")
        decls.append("  FOut mtl_out;\n")
        decls.append(body_conv + "\n")
        for _t, n, dst in outs:
            decls.append(f"  {dst} = mtl_out.{n};\n")
        decls.append("}\n")

    info = {
        "has_ssbo": bool(sbuffers),
        "vertex": p.vertex,
        "both_samplers": sorted(both),
    }
    return "".join(decls), info


def translate_pair(vs_src: str, fs_src: str, shader_name: str = "") -> tuple[str, bool]:
    vp = M.Program(vs_src)
    fp = M.Program(fs_src)
    # Use fragment varyings as link contract (same rule as tools/shaderconv.py)
    link_map = {}
    for n, ty in fp.varyings.items():
        b, w = M.width(ty)
        if n in link_map:
            ob, ow = link_map[n]
            link_map[n] = (ob, max(w, ow))
        else:
            link_map[n] = (b, w)
    link = [(n, b + (str(w) if w > 1 else "")) for n, (b, w) in sorted(link_map.items())]

    # Check if either stage uses SSBOs
    _, _, _, vs_sb, _, _, _, _ = _parse_args(vp)
    _, _, _, fs_sb, _, _, _, _ = _parse_args(fp)
    use_310 = bool(vs_sb or fs_sb)

    vs_code, _ = translate_stage(vs_src, link, use_310, shader_name=shader_name)
    fs_code, _ = translate_stage(fs_src, link, use_310, shader_name=shader_name, frag_varyings=fp.varyings)
    combined = f"#ifdef VERTEX\n{vs_code}#endif\n#ifdef FRAGMENT\n{fs_code}#endif\n"
    return combined, use_310


def _merge_groups(vs_groups, fs_groups):
    globals_sz = 0
    globals_params = {}
    named = {}
    for g_list in (vs_groups, fs_groups):
        for nm, size, ps, ss in g_list:
            if nm in ("VGlobals", "FGlobals", "$Globals"):
                globals_sz = max(globals_sz, size)
                for p in ps:
                    globals_params.setdefault(p[0], p)
            elif nm != "":
                if nm not in named:
                    named[nm] = (nm, size, ps, ss)
    out = [("", 0, [], [])]
    if globals_params:
        out.append(("$Globals", globals_sz, list(globals_params.values()), []))
    out.extend(named.values())
    return out


def _merge_binds(vs_binds, fs_binds, glsl_code: str = ""):
    seen = {}
    for bl in (vs_binds, fs_binds):
        for nm, ty, ix, ex in bl:
            if ty == 1 and nm in ("VGlobals", "FGlobals", "$Globals"):
                continue
            seen.setdefault((nm, ty), (nm, ty, ix, ex))
    out = list(seen.values())
    tex_indices = [ix for _nm, ty, ix, _ex in out if ty == 0]
    next_tex_ix = (max(tex_indices) + 1) if tex_indices else 0
    for nm, ty, _ix, ex in list(out):
        if ty == 0 and f" {nm}_cmp;" in glsl_code and (f"{nm}_cmp", 0) not in seen:
            seen[(f"{nm}_cmp", 0)] = (f"{nm}_cmp", 0, next_tex_ix, ex)
            out.append((f"{nm}_cmp", 0, next_tex_ix, ex))
            next_tex_ix += 1
    return out


def _extract_msl(entry: dict) -> str:
    idx = entry["code"].find(b"#include")
    if idx < 0:
        raise M.Bad("Metal blob entry missing #include")
    return entry["code"][idx:].rstrip(b"\0").decode("utf-8")


def convert_shader_2020_gles3(obj) -> list[str]:
    t = obj.read_typetree()
    name = t["m_ParsedForm"]["m_Name"]
    plats = t.get("platforms", [])
    if 9 in plats:
        return []
    if 14 not in plats:
        return [f"no Metal programs: {name}"]

    pi = plats.index(14)
    cb = bytes(t["compressedBlob"])
    entries = B.parse_platform_blobs(cb, t["offsets"][pi], t["compressedLengths"][pi], t["decompressedLengths"][pi])
    src_cache = {}

    def get_src(bi: int) -> str:
        if bi not in src_cache:
            src_cache[bi] = _extract_msl(entries[bi])
        return src_cache[bi]

    out_entries = []
    made = {}
    notes = []

    for ss in t["m_ParsedForm"]["m_SubShaders"]:
        for ps in ss["m_Passes"]:
            if any(ps[k]["m_SubPrograms"] for k in STAGES[2:]):
                notes.append(f"geom/tess dropped: {name}")
            pvs = ps["progVertex"]["m_SubPrograms"]
            pfs = ps["progFragment"]["m_SubPrograms"]
            if not pvs or not pfs:
                ps["progVertex"]["m_SubPrograms"] = []
                ps["progFragment"]["m_SubPrograms"] = []
                continue

            # Exclude vertex-SSBO subprograms (e.g. PROCEDURAL_INSTANCING_ON) when non-SSBO fallbacks exist,
            # so mobile GPUs with GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS == 0 never fail to link particles.
            def _has_ssbo(bi: int) -> bool:
                pr = M.Program(get_src(bi))
                _, _, _, sb, _, _, _, _ = _parse_args(pr)
                return bool(sb)

            ssbo_cache = {}
            def has_ssbo(bi: int) -> bool:
                if bi not in ssbo_cache:
                    ssbo_cache[bi] = _has_ssbo(bi)
                return ssbo_cache[bi]

            non_ssbo_pvs = [sp for sp in pvs if not has_ssbo(sp["m_BlobIndex"])]
            usable_pvs = non_ssbo_pvs if non_ssbo_pvs else pvs
            if len(usable_pvs) != len(pvs):
                notes.append(f"vertex ssbo dropped: {name}")

            non_inst_pfs = [sp for sp in pfs if "PROCEDURAL_INSTANCING_ON" not in entries[sp["m_BlobIndex"]]["gkw"]]
            usable_pfs = non_inst_pfs if (non_ssbo_pvs and non_inst_pfs) else pfs

            # Index vertex subprograms by (tier, global_kw, local_kw)
            v_by_key = {}
            v_by_tier = {}
            for sp in usable_pvs:
                gk = frozenset(sp["m_GlobalKeywordIndices"])
                lk = frozenset(sp["m_LocalKeywordIndices"])
                tier = sp["m_ShaderHardwareTier"]
                v_by_key[(tier, gk, lk)] = sp
                v_by_tier.setdefault(tier, []).append((gk, lk, sp))

            new_pvs = []
            for fsp in usable_pfs:
                fgk = frozenset(fsp["m_GlobalKeywordIndices"])
                flk = frozenset(fsp["m_LocalKeywordIndices"])
                tier = fsp["m_ShaderHardwareTier"]
                vsp = v_by_key.get((tier, fgk, flk))
                if vsp is None:
                    # Fallback: same tier with largest keyword subset match
                    cands = v_by_tier.get(tier) or v_by_tier.get(0) or []
                    best = None
                    best_score = (-1, -1)
                    for vgk, vlk, cand in cands:
                        if vgk <= fgk and vlk <= flk:
                            sc = (len(vgk) + len(vlk), -(len(vgk ^ fgk) + len(vlk ^ flk)))
                            if sc > best_score:
                                best_score = sc
                                best = cand
                    vsp = best if best is not None else usable_pvs[0]

                vbi = vsp["m_BlobIndex"]
                fbi = fsp["m_BlobIndex"]
                pair_key = (vbi, fbi)
                if pair_key not in made:
                    vs_e = entries[vbi]
                    fs_e = entries[fbi]
                    glsl_code, _use310 = translate_pair(get_src(vbi), get_src(fbi), shader_name=name)
                    merged_gkw = list(dict.fromkeys(vs_e["gkw"] + fs_e["gkw"]))
                    merged_lkw = list(dict.fromkeys(vs_e["lkw"] + fs_e["lkw"]))
                    combined_entry = {
                        "ver": B.BLOB_VER,
                        "type": 4,  # kShaderGpuProgramGLES3
                        "stats": [0, 0, 0, 0],
                        "gkw": merged_gkw,
                        "lkw": merged_lkw,
                        "code": glsl_code.encode("utf-8"),
                        "smap": vs_e["smap"],
                        "ch": [],
                        "groups": _merge_groups(vs_e["groups"], fs_e["groups"]),
                        "binds": _merge_binds(vs_e["binds"], fs_e["binds"], glsl_code),
                    }
                    made[pair_key] = len(out_entries)
                    out_entries.append(combined_entry)

                # Store combined program in progVertex (Unity 2020.3 GLES3 convention)
                sp_out = dict(vsp)
                sp_out["m_BlobIndex"] = made[pair_key]
                sp_out["m_GpuProgramType"] = 4
                sp_out["m_Channels"] = {"m_Channels": [], "m_SourceMap": vsp["m_Channels"]["m_SourceMap"]}
                sp_out["m_GlobalKeywordIndices"] = list(dict.fromkeys(vsp["m_GlobalKeywordIndices"] + fsp["m_GlobalKeywordIndices"]))
                sp_out["m_LocalKeywordIndices"] = list(dict.fromkeys(vsp["m_LocalKeywordIndices"] + fsp["m_LocalKeywordIndices"]))
                new_pvs.append(sp_out)

            ps["progVertex"]["m_SubPrograms"] = new_pvs
            ps["progFragment"]["m_SubPrograms"] = []

    cblob, offs, clens, dlens = B.build_platform_blobs(out_entries)
    t.update(
        platforms=[9],
        offsets=[offs],
        compressedLengths=[clens],
        decompressedLengths=[dlens],
        compressedBlob=cblob,
    )
    obj.save_typetree(t)
    return notes
