"""Annotate runtime.log addresses: mac:0x.. via Il2CppDumper names, UnityPlayer.dll via its PDB, CcrRuntime.dll via its symbols."""
import sys, re, subprocess, bisect, os, pickle
here = os.path.dirname(os.path.abspath(__file__)); W = here + '/../work'
sys.path.insert(0, here)
import disas
bn = os.listdir(W + '/llvm')[0]; SY = W + '/llvm/' + bn + '/bin/llvm-symbolizer.exe'
fs = disas.fs; sy = disas.sy
objs = {'UnityPlayer.dll': W + '/unitywin/player/Variations/win64_nondevelopment_il2cpp/UnityPlayer.dll', 'CcrRuntime.dll': here + '/../build/CcrRuntime.dll'}
txt = open(sys.argv[1], errors='replace').read(); need = {}
for m in re.finditer(r'(UnityPlayer\.dll|CcrRuntime\.dll)\+(0x[0-9a-f]+)', txt): need.setdefault(m[1], set()).add(m[2])
res = {}
for o, a in need.items():
    a = sorted(a); r = subprocess.run([SY, '--obj=' + objs[o], '--relative-address', '--functions=linkage', '--demangle'] + a, capture_output=True, text=True).stdout.strip().split('\n\n')
    for x, y in zip(a, r): res[(o, x)] = y.split('\n')[0]
def f(l):
    m = re.search(r'mac:(0x[0-9a-f]+)', l)
    if m: a = int(m[1], 16); k = fs[bisect.bisect_right(fs, a - 1) - 1]; return l + '   ' + (sy.get(k) or 'sub_%x' % k) + '+%#x' % (a - k)
    m = re.search(r'(UnityPlayer\.dll|CcrRuntime\.dll)\+(0x[0-9a-f]+)', l)
    return l + '   ' + res.get((m[1], m[2]), '')[:150] if m else l
for l in txt.splitlines(): print(f(l))
