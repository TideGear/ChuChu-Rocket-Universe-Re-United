import sys, lief
p, what = sys.argv[1], sys.argv[2]
with open(p, 'rb') as f:  # lief cannot open a path with accented letters on Windows
    b = lief.MachO.parse(f.read()).at(0)
if 'i' in what:
    libs = {}
    for s in b.imported_symbols:
        bi = s.binding_info if s.has_binding_info else None
        lib = bi.library.name.split('/')[-1] if bi and bi.has_library else '?'
        libs.setdefault(lib, set()).add(s.name)
    for l, v in libs.items(): print('##', l, len(v)); print(' '.join(sorted(v)))
if 'e' in what:
    print('## exports'); print(' '.join(sorted(s.name for s in b.exported_symbols)))
if 'a' in what:
    print('## all'); print('\n'.join(sorted({'%#x %s' % (s.value, s.name) for s in b.symbols if s.value})))
