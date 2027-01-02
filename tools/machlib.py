"""Shared Mach-O helpers: raw image, dyld rebase/bind opcodes, function starts, compact unwind."""
import struct, collections

def uleb(b, p):
    r = s = 0
    while True:
        c = b[p]; p += 1
        r |= (c & 0x7f) << s; s += 7
        if not c & 0x80: return r, p

def sleb(b, p):
    r = s = 0
    while True:
        c = b[p]; p += 1
        r |= (c & 0x7f) << s; s += 7
        if not c & 0x80:
            if c & 0x40: r -= 1 << s
            return r, p

Seg = collections.namedtuple('Seg', 'name va vs fo fs')
Sec = collections.namedtuple('Sec', 'name seg va size off flags')

class Image:
    def __init__(self, path):
        raw = open(path, 'rb').read()
        if raw[:4] == b'\xca\xfe\xba\xbe':                     # a universal file: take its Intel part
            arch = [struct.unpack_from('>5I', raw, 8 + 20 * i) for i in range(struct.unpack_from('>I', raw, 4)[0])]
            raw = next(raw[off:off + size] for cpu, _, off, size, _ in arch if cpu == 0x1000007)
        self.raw = raw
        assert raw[:4] == b'\xcf\xfa\xed\xfe'
        ncmds = struct.unpack_from('<I', raw, 16)[0]
        p = 32; self.segs = []; self.secs = []; self.cmds = {}
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from('<II', raw, p)
            if cmd == 0x19:
                nm = raw[p+8:p+24].rstrip(b'\0').decode()
                va, vs, fo, fs = struct.unpack_from('<4Q', raw, p + 24)
                n = struct.unpack_from('<I', raw, p + 64)[0]
                self.segs.append(Seg(nm, va, vs, fo, fs))
                for i in range(n):
                    q = p + 72 + i * 80
                    self.secs.append(Sec(raw[q:q+16].rstrip(b'\0').decode(), nm, *struct.unpack_from('<QQI', raw, q + 32), struct.unpack_from('<I', raw, q + 64)[0]))
            self.cmds.setdefault(cmd, p); p += sz
        self.dyld = struct.unpack_from('<10I', raw, self.cmds[0x80000022] + 8)
    def sec(self, name, seg=None): return next(s for s in self.secs if s.name == name and seg in (None, s.seg))
    def mem(self):
        """Flat image of everything except __LINKEDIT."""
        end = max(s.va + s.vs for s in self.segs if s.name != '__LINKEDIT')
        m = bytearray(end)
        for s in self.segs:
            if s.name != '__LINKEDIT': m[s.va:s.va + s.fs] = self.raw[s.fo:s.fo + s.fs]
        return m
    def function_starts(self):
        off, sz = struct.unpack_from('<II', self.raw, self.cmds[0x26] + 8)
        p, a, out = off, 0, []
        while p < off + sz:
            d, p = uleb(self.raw, p)
            if d == 0: break
            a += d; out.append(a)
        return out
    def data_in_code(self):
        if 0x29 not in self.cmds: return []
        off, sz = struct.unpack_from('<II', self.raw, self.cmds[0x29] + 8)
        return [struct.unpack_from('<IHH', self.raw, off + i) for i in range(0, sz, 8)]
    def rebases(self):
        b = self.raw; p, end = self.dyld[0], self.dyld[0] + self.dyld[1]; out = []; a = 0
        while p < end:
            op, im = b[p] & 0xf0, b[p] & 0xf; p += 1
            if op == 0: break
            elif op == 0x10: assert im == 1
            elif op == 0x20: o, p = uleb(b, p); a = self.segs[im].va + o
            elif op == 0x30: o, p = uleb(b, p); a += o
            elif op == 0x40: a += im * 8
            elif op in (0x50, 0x60):
                n = im
                if op == 0x60: n, p = uleb(b, p)
                for _ in range(n): out.append(a); a += 8
            elif op == 0x70: out.append(a); o, p = uleb(b, p); a += 8 + o
            elif op == 0x80:
                n, p = uleb(b, p); s, p = uleb(b, p)
                for _ in range(n): out.append(a); a += 8 + s
            else: raise ValueError(hex(op))
            a &= 2**64 - 1
        return out
    def binds(self):
        """(va, symbol, addend, kind) for regular, weak and lazy binds."""
        out = []; b = self.raw
        for kind, i in (('bind', 2), ('weak', 4), ('lazy', 6)):
            p, end = self.dyld[i], self.dyld[i] + self.dyld[i+1]; a = 0; sym = None; add = 0
            while p < end:
                op, im = b[p] & 0xf0, b[p] & 0xf; p += 1
                if op == 0:
                    if kind != 'lazy': break
                elif op == 0x10 or op == 0x30: pass
                elif op == 0x20: _, p = uleb(b, p)
                elif op == 0x40: e = b.index(b'\0', p); sym = b[p:e].decode(); p = e + 1; self_flags = im
                elif op == 0x50: assert im == 1
                elif op == 0x60: add, p = sleb(b, p)
                elif op == 0x70: o, p = uleb(b, p); a = self.segs[im].va + o
                elif op == 0x80: o, p = uleb(b, p); a += o
                elif op == 0x90: out.append((a & (2**64-1), sym, add, kind)); a += 8
                elif op == 0xA0: out.append((a & (2**64-1), sym, add, kind)); o, p = uleb(b, p); a += 8 + o
                elif op == 0xB0: out.append((a & (2**64-1), sym, add, kind)); a += 8 + im * 8
                elif op == 0xC0:
                    n, p = uleb(b, p); s, p = uleb(b, p)
                    for _ in range(n): out.append((a & (2**64-1), sym, add, kind)); a += 8 + s
                else: raise ValueError(hex(op))
                a &= 2**64 - 1
        return out
    def exports(self):
        b = self.raw; base, sz = self.dyld[8], self.dyld[9]; out = {}
        def walk(p, pre):
            t, q = uleb(b, p)
            if t:
                fl, r = uleb(b, q)
                if not fl & 8: ad, r = uleb(b, r); out[pre.decode()] = ad
            q += t; n = b[q]; q += 1
            for _ in range(n):
                e = b.index(b'\0', q); s = b[q:e]; o, q2 = uleb(b, e + 1); walk(base + o, pre + s); q = q2
        walk(base, b'')
        return out
    def unwind(self):
        """list of (func_start, encoding, lsda or 0, personality or 0)"""
        s = self.sec('__unwind_info'); b = self.raw[s.off:s.off + s.size]
        ver, ceo, cec, po, pc, io, ic = struct.unpack_from('<7I', b, 0)
        common = struct.unpack_from('<%dI' % cec, b, ceo)
        lsda = {}; out = []; idx = [struct.unpack_from('<3I', b, io + 12 * i) for i in range(ic)]
        lo, hi = idx[0][2], idx[-1][2]
        for q in range(lo, hi, 8): f, l = struct.unpack_from('<II', b, q); lsda[f] = l
        for i in range(ic - 1):
            fo, sp, _ = idx[i]
            if not sp: continue
            kind = struct.unpack_from('<I', b, sp)[0]
            if kind == 2:
                eo, n = struct.unpack_from('<HH', b, sp + 4)
                for k in range(n): f, e = struct.unpack_from('<II', b, sp + eo + 8 * k); out.append((f, e))
            else:
                eo, n, xo, xn = struct.unpack_from('<4H', b, sp + 4)
                loc = struct.unpack_from('<%dI' % xn, b, sp + xo)
                for k in range(n):
                    v = struct.unpack_from('<I', b, sp + eo + 4 * k)[0]; ei = v >> 24
                    out.append((fo + (v & 0xffffff), common[ei] if ei < cec else loc[ei - cec]))
        self.unwind_end = idx[-1][0]
        self.personalities = struct.unpack_from('<%dI' % pc, b, po)
        return [(f, e, lsda.get(f, 0)) for f, e in out]


if __name__ == "__main__":  # machlib.py in out : the Intel part of a universal file, or a copy of a file that is not one
    import sys
    with open(sys.argv[2], "wb") as f: f.write(Image(sys.argv[1]).raw)
