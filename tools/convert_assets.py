"""Convert the Mac player's data files for the Windows D3D11 player.  convert_assets.py <Data dir> <out Data dir> [only-substring]"""
import sys, os, shutil, time, traceback
from concurrent.futures import ProcessPoolExecutor, as_completed
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from source import long_path
WIN64 = 19

def serialized(f):
    from UnityPy.files import SerializedFile
    if isinstance(f, SerializedFile): yield f
    elif hasattr(f, 'files'):
        for x in f.files.values(): yield from serialized(x)

def convert(src, dst):
    import UnityPy
    from shaderconv import convert_shader, convert_compute
    from UnityPy.enums import BuildTarget
    with open(src, 'rb') as fh: env = UnityPy.load(fh.read())  # UnityPy cannot open a long path itself, and says nothing
    top = env.file; notes = []
    sfs = list(serialized(top)) if top is not None else []
    if not sfs: return None
    for sf in sfs:
        sf._m_target_platform = WIN64; sf.target_platform = BuildTarget(WIN64); sf.mark_changed()
        for o in sf.objects.values():
            n = o.type.name
            if n == 'Shader' and convert_shader: r = convert_shader(o); notes += r or []
            elif n == 'ComputeShader' and convert_compute: r = convert_compute(o); notes += r or []
            elif n == 'BuildSettings':
                t = o.read_typetree(); t['m_GraphicsAPIs'] = [2]; o.save_typetree(t)
            elif n == 'PlayerSettings':
                t = o.read_typetree(); t.update(productName='ChuChu Rocket! Universe', defaultIsNativeResolution=True, defaultScreenWidth=3840, defaultScreenHeight=2160, fullscreenMode=1, displayResolutionDialog=0, resizableWindow=True, allowFullscreenSwitch=True, visibleInBackground=True, submitAnalytics=False)
                o.save_typetree(t)
    data = top.save(packer='lz4') if top.__class__.__name__ == 'BundleFile' else top.save()
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, 'wb') as fh: fh.write(data)
    return notes

def job(a):
    try: return a, convert(*a), None
    except Exception: return a, None, traceback.format_exc()

if __name__ == '__main__':
    S, D = long_path(sys.argv[1]), long_path(sys.argv[2]); only = sys.argv[3] if len(sys.argv) > 3 else None; jobs = []; t0 = time.time()
    for d, _, fs in os.walk(S):
        for f in fs:
            if ':' in f: continue
            p = os.path.join(d, f); q = os.path.join(D, os.path.relpath(p, S))
            if only and only not in p: continue
            with open(p, 'rb') as fh: h = fh.read(48)
            if h[:7] == b'UnityFS' or (f in ('globalgamemanagers', 'unity_builtin_extra', 'unity default resources') or f.endswith('.assets') or f.startswith('level')) and 'AssetBundles' not in p: jobs.append((p, q))
            elif only is None or not os.path.exists(q): os.makedirs(os.path.dirname(q), exist_ok=True); shutil.copyfile(p, q)
    jobs.sort(key=lambda j: -os.path.getsize(j[0])); bad = 0; notes = {}
    with ProcessPoolExecutor(12) as ex:
        for a, r, e in ex.map(job, jobs):
            if e: bad += 1; print('FAILED', a[0], '\n', e)
            elif r is None: shutil.copyfile(*a); print('copied (no serialized data)', a[0])
            else:
                for n in r: notes.setdefault(n, []).append(os.path.basename(a[0]))
    for n, w in sorted(notes.items()): print(n, '|', len(w), w[0])
    print('converted %d files, %d failed, %.1f s' % (len(jobs) - bad, bad, time.time() - t0)); sys.exit(bad != 0)
