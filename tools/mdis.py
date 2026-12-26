"""mdis.py <Class$$Method substring>... : disassemble managed methods by name, calls and string literals only (-a for all)."""
import sys, json, re, subprocess
allm = '-a' in sys.argv; want = [a for a in sys.argv[1:] if a != '-a']; j = json.load(open('work/dump/script.json', encoding='utf-8')); ms = sorted((m['Address'], m['Name']) for m in j['ScriptMethod'])
adr = [a for a, _ in ms]; import bisect
nm = {a: n for a, n in ms}
lit = {s['Address']: s['Value'] for s in j['ScriptString']}; meta = {m['Address']: m['Name'] for m in j.get('ScriptMetadata', [])}; meta.update({m['Address']: m['Name'] for m in j.get('ScriptMetadataMethod', [])})
sys.path.insert(0, 'tools'); import capstone, struct
f = open('work/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib', 'rb').read(); md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = True
from machlib import *
base = 0
if f[:4] in (b'\xca\xfe\xba\xbe',): 
    for i in range(struct.unpack('>I', f[4:8])[0]):
        c, _, o, s, _ = struct.unpack_from('>5I', f, 8 + 20 * i)
        if c == 0x1000007: base = o
for w in want:
    hit = [(a, n) for a, n in ms if re.search(w, n)][:12]
    for a, n in hit:
        e = next((x for x in adr[bisect.bisect_right(adr, a):] if x > a), a + 0x400); print('=====', hex(a), n, e - a)
        for i in md.disasm(f[base + a:base + min(e, a + 0x3000)], a):
            t = ''
            for o in i.operands:
                if o.type == 3 and o.mem.base == capstone.x86.X86_REG_RIP:
                    x = i.address + i.size + o.mem.disp; t = ('"%s"' % lit[x][:90]) if x in lit else meta.get(x, '')
                elif o.type == 2: t = nm.get(o.imm, '') if i.mnemonic in ('call', 'jmp') else ''
            if allm or t or i.mnemonic in ('call',) or i.mnemonic[0] == 'j' or i.mnemonic in ('cmp', 'test', 'ret'): print('  %x %s %s %s' % (i.address, i.mnemonic, i.op_str, '; ' + t if t else ''))
