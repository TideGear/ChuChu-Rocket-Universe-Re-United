"""Disassemble part of a small Objective-C plugin with selectors, strings and imports resolved."""
import sys, lief, capstone, struct
b = lief.MachO.parse(sys.argv[1]).at(0); segs = [(s.virtual_address, bytes(s.content)) for s in b.sections if s.type != lief.MachO.Section.TYPE.ZEROFILL]
def rd(a, n):
    for v, c in segs:
        if v <= a < v + len(c): return c[a-v:a-v+n]
    return b''
def cs(a): x = rd(a, 200); return x.split(b'\0')[0].decode(errors='replace') if x else ''
sec = lambda a: next((s for s in b.sections if s.virtual_address <= a < s.virtual_address + s.size), None)
bind = {x.address: x.symbol.name for x in b.bindings if x.has_symbol}
stubs = {}; ss = next((s for s in b.sections if s.name == '__stubs'), None)
if ss:
    c = bytes(ss.content)
    for o in range(0, len(c), 6): stubs[ss.virtual_address + o] = bind.get(ss.virtual_address + o + 6 + struct.unpack_from('<i', c, o + 2)[0], '?')
syms = {s.value: s.name for s in b.symbols if s.value and s.name and not s.name.startswith('/')}
def note(a):
    s = sec(a); n = s.name if s else ''
    if n == '__objc_selrefs': return '@selector(%s)' % cs(struct.unpack('<Q', rd(a, 8))[0])
    if n in ('__cstring', '__objc_methname'): return repr(cs(a))
    if n == '__cfstring': return '@' + repr(cs(struct.unpack('<Q', rd(a + 16, 8))[0]))
    if n in ('__literal4', '__literal8', '__literal16', '__const'): return 'f32 %g f64 %g' % (struct.unpack('<f', rd(a, 4))[0], struct.unpack('<d', rd(a, 8))[0])
    return bind.get(a) or syms.get(a) or n
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = True
for r in sys.argv[2:]:
    a, n = (int(x, 0) for x in r.split('+')); print('----', syms.get(a, hex(a)))
    for i in md.disasm(rd(a, n), a):
        t = ''
        for o in i.operands:
            if o.type == 3 and o.mem.base == capstone.x86.X86_REG_RIP: t = note(i.address + i.size + o.mem.disp)
            elif o.type == 2 and i.mnemonic == 'call': t = stubs.get(o.imm) or syms.get(o.imm, '')
        print('%x %s %s %s' % (i.address, i.mnemonic, i.op_str, '; ' + t if t else ''))
