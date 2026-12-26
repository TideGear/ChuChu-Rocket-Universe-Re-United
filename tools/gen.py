"""Generate gen/icalls.cpp (engine-call ABI thunks) and gen/api.inc (il2cpp_* export thunks)."""
import sys, json, re, collections
sys.path.insert(0, 'tools')
raw = open('work/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib', 'rb').read()
names = sorted({s.decode('latin1') for s in raw[0x14eebc0:0x14eebc0 + 0x40b7c].split(b'\0') if re.match(rb'^[\w.+/`<>]+::[\w.<>]+(\(.*\))?$', s)})
by = collections.defaultdict(list)
for m in json.load(open('work/dump/script.json'))['ScriptMethod']: by[m['Name']].append(m['Signature'])
T = {'int32_t', 'uint32_t', 'int64_t', 'uint64_t', 'int16_t', 'uint16_t', 'int8_t', 'uint8_t', 'float', 'double', 'bool', 'intptr_t', 'uintptr_t', 'void'}
CS = {'System.Single': 'float', 'System.Double': 'double', 'System.Int32': 'int32_t', 'System.Boolean': 'bool'}
def ty(t): t = t.strip(); return 'void*' if t.endswith('*') else t if t in T else sys.exit('type ' + t)
out = ['#include "../src/rt.h"', '#include "../src/icall.h"']; tab = []; k = 0; short = collections.defaultdict(list)
for n in names:
    q, _, a = n.partition('('); want = [x for x in a.rstrip(')').split(',') if x]; best = None
    for s in by.get(q.replace('::', '$$').replace('/', '.').replace('+', '.'), []):
        ret, ar = s.split('(', 1); p = [x.strip().rsplit(' ', 1) for x in ar.rstrip(');').split(',')]
        p = [(ty(x[0]), x[1]) for x in p if x[1] != 'method']; nt = [x for x in p if x[1] != '__this']
        if len(nt) != len(want): continue
        if all(CS.get(w, t) == t for w, (t, _) in zip(want, nt)): best = (ty(ret.strip().rsplit(' ', 1)[0]), [t for t, _ in p]); break
    if not best: continue
    r, p = best; d = ', '.join('%s a%d' % (t, i) for i, t in enumerate(p)); c = ', '.join('a%d' % i for i in range(len(p)))
    out.append('static %s (*f%d)(%s); static SV %s t%d(%s) { return f%d(%s); }' % (r, k, ', '.join(p), r, k, d, k, c)); tab.append((n, k)); short[q].append(k); k += 1
out.append('const ICall g_icalls[] = {'); out += ['  {"%s", (void**)&f%d, (void*)t%d},' % (n, i, i) for n, i in tab]; out.append('  {nullptr, nullptr, nullptr}};')
open('gen/icalls.cpp', 'w').write('\n'.join(out) + '\n')
ex = [l.strip() for l in open('work/mac_exports.txt') if l.strip()]
special = {'il2cpp_add_internal_call', 'il2cpp_resolve_icall', 'il2cpp_set_find_plugin_callback', 'il2cpp_register_log_callback', 'il2cpp_unity_install_unitytls_interface', 'il2cpp_set_memory_callbacks', 'il2cpp_unity_liveness_calculation_begin', 'il2cpp_current_thread_walk_frame_stack', 'il2cpp_thread_walk_frame_stack', 'il2cpp_init', 'il2cpp_init_utf16', 'il2cpp_thread_attach', 'il2cpp_gchandle_new', 'il2cpp_gchandle_new_weakref', 'il2cpp_class_is_subclass_of'}
open('gen/api.inc', 'w').write('\n'.join('API(%s)' % e for e in ex if e not in special) + '\n')
print('icall thunks', k, 'overloaded short names', {q: len(v) for q, v in short.items() if len(v) > 1}, 'api', len(ex) - len(special))
