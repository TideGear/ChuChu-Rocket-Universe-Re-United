"""Unity 2020.3.12f1 compiled-shader blob codec (version 201806140, multi-segment)."""
import struct
import lz4.block

BLOB_VER = 201806140


def _i(b: bytes, x: int) -> int:
    return struct.unpack_from("<i", b, x)[0]


def _s(b: bytes, x: int) -> tuple[str, int]:
    l = _i(b, x)
    return b[x + 4 : x + 4 + l].decode("utf-8", "replace"), x + 4 + ((l + 3) & ~3)


def _ps(s: str) -> bytes:
    e = s.encode("utf-8")
    return struct.pack("<i", len(e)) + e + bytes(-len(e) % 4)


def _params(b: bytes, x: int):
    c = _i(b, x)
    x += 4
    out = []
    for _ in range(c):
        n, x = _s(b, x)
        out.append((n,) + struct.unpack_from("<6i", b, x))
        x += 24
    return out, x


def _pack_params(ps) -> bytes:
    return struct.pack("<i", len(ps)) + b"".join(_ps(p[0]) + struct.pack("<6i", *p[1:]) for p in ps)


def parse_entry(e: bytes) -> dict:
    ver, ty, *st = struct.unpack_from("<6i", e, 0)
    if ver != BLOB_VER:
        raise ValueError(f"Unsupported Unity 2020.3 shader blob version {ver} (expected {BLOB_VER})")
    x = 24
    ngk = _i(e, x)
    x += 4
    gkw = []
    for _ in range(ngk):
        s, x = _s(e, x)
        gkw.append(s)
    nlk = _i(e, x)
    x += 4
    lkw = []
    for _ in range(nlk):
        s, x = _s(e, x)
        lkw.append(s)
    clen = _i(e, x)
    code = e[x + 4 : x + 4 + clen]
    x += 4 + ((clen + 3) & ~3)
    sm, nch = struct.unpack_from("<2i", e, x)
    x += 8
    ch = [struct.unpack_from("<2i", e, x + 8 * i) for i in range(nch)]
    x += 8 * nch
    ng = _i(e, x)
    x += 4
    gs = []
    for _ in range(ng):
        nm, x = _s(e, x)
        size = _i(e, x)
        ps, x = _params(e, x + 4)
        ns = _i(e, x)
        x += 4
        ss = []
        for _ in range(ns):
            sn, x = _s(e, x)
            a = struct.unpack_from("<3i", e, x)
            sp, x = _params(e, x + 12)
            ss.append((sn, *a, sp))
        gs.append((nm, size, ps, ss))
    nb = _i(e, x)
    x += 4
    bs = []
    for _ in range(nb):
        nm, x = _s(e, x)
        t, ix = struct.unpack_from("<2i", e, x)
        k = 2 if t == 0 else 1
        bs.append((nm, t, ix, list(struct.unpack_from(f"<{k}i", e, x + 8))))
        x += 8 + 4 * k
    if x != len(e):
        raise ValueError(f"Trailing bytes in shader blob entry: parsed {x} of {len(e)}")
    return dict(ver=ver, type=ty, stats=st, gkw=gkw, lkw=lkw, code=code, smap=sm, ch=ch, groups=gs, binds=bs)


def pack_entry(d: dict) -> bytes:
    o = [
        struct.pack("<6i", BLOB_VER, d["type"], *d["stats"]),
        struct.pack("<i", len(d["gkw"])),
        *(_ps(k) for k in d["gkw"]),
        struct.pack("<i", len(d["lkw"])),
        *(_ps(k) for k in d["lkw"]),
        struct.pack("<i", len(d["code"])),
        d["code"],
        bytes(-len(d["code"]) % 4),
        struct.pack("<2i", d["smap"], len(d["ch"])),
        *(struct.pack("<2i", *c) for c in d["ch"]),
        struct.pack("<i", len(d["groups"])),
    ]
    for nm, size, ps, ss in d["groups"]:
        o.extend([
            _ps(nm),
            struct.pack("<i", size),
            _pack_params(ps),
            struct.pack("<i", len(ss)),
        ])
        for s in ss:
            o.extend([_ps(s[0]), struct.pack("<3i", *s[1:4]), _pack_params(s[4])])
    o.append(struct.pack("<i", len(d["binds"])))
    for nm, t, ix, ex in d["binds"]:
        o.append(_ps(nm) + struct.pack("<2i", t, ix) + struct.pack(f"<{len(ex)}i", *ex))
    return b"".join(o)


def parse_platform_blobs(compressed_blob: bytes, offsets, clens, dlens) -> list[dict]:
    segs = [
        lz4.block.decompress(compressed_blob[o0 : o0 + c0], uncompressed_size=d0)
        for o0, c0, d0 in zip(offsets, clens, dlens)
    ]
    dec0 = segs[0]
    n = struct.unpack_from("<I", dec0, 0)[0]
    out = []
    for k in range(n):
        eo, el, si = struct.unpack_from("<3I", dec0, 4 + 12 * k)
        out.append(parse_entry(segs[si][eo : eo + el]))
    return out


def build_platform_blobs(entries: list[dict], max_seg_size: int = 16 * 1024 * 1024):
    """Pack entries into 1+ LZ4 segments matching Unity 2020.3's 12-byte TOC layout."""
    raw_entries = [pack_entry(e) for e in entries]
    toc_size = 4 + 12 * len(raw_entries)
    segs: list[bytearray] = [bytearray(toc_size)]
    toc = []
    for raw in raw_entries:
        if len(segs[-1]) + len(raw) > max_seg_size and len(segs[-1]) > (toc_size if len(segs) == 1 else 0):
            segs.append(bytearray())
        si = len(segs) - 1
        eo = len(segs[si])
        segs[si].extend(raw)
        toc.append((eo, len(raw), si))
    struct.pack_into("<I", segs[0], 0, len(raw_entries))
    for k, (eo, el, si) in enumerate(toc):
        struct.pack_into("<3I", segs[0], 4 + 12 * k, eo, el, si)

    cblob = bytearray()
    offsets = []
    clens = []
    dlens = []
    for seg in segs:
        sb = bytes(seg)
        comp = lz4.block.compress(sb, mode="high_compression", compression=9, store_size=False)
        offsets.append(len(cblob))
        clens.append(len(comp))
        dlens.append(len(sb))
        cblob.extend(comp)
    return bytes(cblob), offsets, clens, dlens
