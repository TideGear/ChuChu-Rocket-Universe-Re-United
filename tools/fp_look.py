import sys, lief, capstone
b = lief.MachO.parse(sys.argv[1]).at(0)
start, n = int(sys.argv[2], 0), int(sys.argv[3], 0)
t = next(s for s in b.sections if s.name == '__text')
data = bytes(t.content)[start - t.virtual_address:][:n]
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
for i in md.disasm(data, start): print('%#x %s %s' % (i.address, i.mnemonic, i.op_str))
