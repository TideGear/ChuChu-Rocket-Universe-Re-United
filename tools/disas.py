"""disas.py <addr> [len]  - disassemble the Mac GameAssembly with symbol names from Il2CppDumper"""
import sys, json, bisect, capstone, os, pickle; sys.path.insert(0, os.path.dirname(__file__))
from machlib import Image
R = os.path.join(os.path.dirname(__file__), '..', 'work')
im = Image(R + '/dmg/Chu Chu Rocket Universe.app/Contents/Frameworks/GameAssembly.dylib')
c = R + '/syms.pkl'
if not os.path.exists(c):
    js = json.load(open(R + '/dump/script.json')); d = {m['Address']: m['Name'] for m in js['ScriptMethod']}
    for n, a in im.exports().items(): d[a] = n
    pickle.dump(d, open(c, 'wb'))
sy = pickle.load(open(c, 'rb'))
binds = {a: s for a, s, _, _ in im.binds()}
def stub(a):
    if im.raw[a:a+2] == b'\xff\x25': return binds.get(a + 6 + int.from_bytes(im.raw[a+2:a+6], 'little', signed=True))
fs = im.function_starts()
if __name__ == '__main__':
    a = int(sys.argv[1], 0); k = bisect.bisect_right(fs, a) - 1
    if len(sys.argv) > 2: end = a + int(sys.argv[2], 0)
    else: a = fs[k]; end = fs[k+1]
    print('func', hex(fs[k]), sy.get(fs[k]))
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    for i in md.disasm(im.raw[a:end], a):
        x = ''
        if i.mnemonic in ('call', 'jmp') and i.op_str.startswith('0x'):
            t = int(i.op_str, 16); x = sy.get(t) or stub(t) or ''
        elif 'rip' in i.op_str:
            import re; m = re.search(r'rip ([+-]) (0x[0-9a-f]+)', i.op_str)
            if m:
                t = i.address + i.size + int(m[1] + m[2], 16); x = '%#x' % t
                if t in binds: x += ' ' + binds[t]
                elif 0x14eebc0 <= t < 0x152f73c: x += ' "' + im.raw[t:im.raw.index(b'\0', t)][:80].decode('latin1') + '"'
        print('%#x  %-7s %s  %s' % (i.address, i.mnemonic, i.op_str, '; ' + x if x else ''))
