import sys, lief, collections
for p in sys.argv[1:]:
    b = lief.MachO.parse(p).at(0)
    print('=====', p.split('/')[-1], b.header.cpu_type, 'base', hex(b.imagebase))
    for c in b.commands:
        print('  cmd', c.command.name if hasattr(c.command,'name') else c.command, c.size)
    for s in b.segments:
        print('  SEG %-14s va %#x vs %#x fo %#x fs %#x prot %s' % (s.name, s.virtual_address, s.virtual_size, s.file_offset, s.file_size, s.init_protection))
        for x in s.sections:
            print('     %-18s %#x %#x off %#x type %s' % (x.name, x.virtual_address, x.size, x.offset, str(x.type).split('.')[-1]))
    for l in b.libraries: print('  LIB', l.name)
    print('  symbols', len(b.symbols), 'exports', len(b.exported_symbols), 'imports', len(b.imported_symbols))
