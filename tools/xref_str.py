"""Find RIP-relative references to C strings, print the containing function's disassembly."""
import sys, struct, lief, capstone, bisect
path, names = sys.argv[1], sys.argv[2:]
raw = open(path, 'rb').read()
b = lief.MachO.parse(path).at(0)
fs = sorted(b.function_starts.functions) if b.function_starts else []
code = [s for s in b.sections if s.name in ('__text', 'il2cpp')]
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
for n in names:
    pos = raw.find(n.encode() + b'\0')
    while pos != -1:
        print('== string', n, hex(pos))
        for s in code:
            lo, hi = s.virtual_address, s.virtual_address + s.size
            buf = raw[lo:hi]
            # scan disp32 candidates: lea reg,[rip+d] = 48/4C 8D modrm(05|0d|15|1d|25|2d|35|3d) d32
            i = buf.find(b'\x8d')
            while i != -1 and i + 6 <= len(buf):
                if (buf[i+1] & 0xC7) == 5 and lo + i + 6 + struct.unpack_from('<i', buf, i + 2)[0] == pos:
                    a = lo + i - 1
                    k = bisect.bisect_right(fs, a) - 1
                    f, e = fs[k], fs[k+1] if k + 1 < len(fs) else a + 0x100
                    print('-- ref at', hex(a), 'func', hex(f), hex(e))
                    for ins in md.disasm(raw[f:min(e, f + 0x400)], f):
                        print('  %#x %s %s' % (ins.address, ins.mnemonic, ins.op_str))
                i = buf.find(b'\x8d', i + 1)
        pos = raw.find(n.encode() + b'\0', pos + 1)
