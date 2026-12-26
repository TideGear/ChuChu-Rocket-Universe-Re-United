"""List shader platforms, unity version and target platform for each serialized file / bundle."""
import sys, os, collections
from concurrent.futures import ProcessPoolExecutor
import UnityPy

PLAT = {0:'gl',4:'d3d11',5:'gles2',9:'gles3',14:'metal',15:'glcore',18:'vulkan'}

def scan(path):
    out = []
    try:
        env = UnityPy.load(path)
        shaders = []
        types = collections.Counter()
        meta = set()
        for f in env.files.values():
            stack = [f]
            while stack:
                x = stack.pop()
                if hasattr(x, 'objects'):
                    meta.add((x.unity_version, str(x.target_platform)))
                elif hasattr(x, 'files'):
                    stack.extend(x.files.values())
        for o in env.objects:
            types[o.type.name] += 1
            if o.type.name == 'Shader':
                try:
                    t = o.read_typetree()
                    pf = t['m_ParsedForm']
                    shaders.append((pf['m_Name'], tuple(t.get('platforms', [])), len(t.get('compressedBlob', b''))))
                except Exception as e:
                    shaders.append(('ERR %r' % e, (), 0))
        return path, sorted(meta), dict(types), shaders
    except Exception as e:
        return path, 'ERR %r' % e, {}, []

if __name__ == '__main__':
    root = sys.argv[1]
    paths = []
    for d, _, fs in os.walk(root):
        for f in fs:
            if ':' in f or f.endswith(('.resS', '.resource', '.json', '.txt', '.config', '.dat', '.xml', '.plist')): continue
            if 'level_definitions' in d and len(sys.argv) < 3: continue
            paths.append(os.path.join(d, f))
    paths.sort(key=os.path.getsize, reverse=True)
    allsh = {}
    with ProcessPoolExecutor(14) as ex:
        for p, meta, types, sh in ex.map(scan, paths):
            print(os.path.relpath(p, root), meta, 'shaders=%d' % len(sh), {k: v for k, v in sorted(types.items(), key=lambda z: -z[1])[:7]})
            for n, pl, sz in sh:
                allsh.setdefault((n, pl), []).append((os.path.basename(p), sz))
    print('\n== shaders')
    for (n, pl), w in sorted(allsh.items()):
        print(n, [PLAT.get(x, x) for x in pl], len(w), max(s for _, s in w))
