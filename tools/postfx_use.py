import sys,os,collections,struct
from concurrent.futures import ProcessPoolExecutor
S='work/dmg/Chu Chu Rocket Universe.app/Contents/Resources/Data'
W={'AmbientOcclusion','AutoExposure','Bloom','ChromaticAberration','ColorGrading','DepthOfField','Fog','Grain','LensDistortion','MotionBlur','ScreenSpaceReflections','Vignette','PostProcessLayer','PostProcessVolume','PostProcessProfile','PostProcessDebug'}
def job(p):
    import UnityPy; out=[]
    try: env=UnityPy.load(p)
    except Exception: return 'S',{},out
    sc={}
    for o in env.objects:
        if o.type.name=='MonoScript':
            t=o.read_typetree(); sc[o.path_id]=t['m_ClassName']
    for o in env.objects:
        if o.type.name=='MonoBehaviour':
            d=o.get_raw_data(); 
            # m_GameObject PPtr(4+8) m_Enabled(1+3) m_Script PPtr(4+8)
            fid,pid=struct.unpack_from('<iq',d,16); ext=o.assets_file.externals[fid-1].path if fid else ''
            out.append((os.path.basename(p),o.path_id,pid,ext,d if len(d)<20000 else b''))
    return os.path.basename(p),sc,out
if __name__=='__main__':
    ps=[os.path.join(d,f) for d,_,x in os.walk(S) for f in x if ':' not in f and 'level_def' not in d and not f.endswith(('.resS','.dat','.bytes','.config'))]; sc={}; al=[]
    with ProcessPoolExecutor(14) as ex:
        for n,s,o in ex.map(job,ps): sc.update(s); al+=o
    c=collections.Counter()
    for f,pi,pid,ext,d in al:
        k=sc.get(pid)
        if k in W: c[k,f]+=1
    for k,v in sorted(c.items()): print(v,k)
    for f,pi,pid,ext,d in al:
        k=sc.get(pid)
        if k in('ColorGrading','AmbientOcclusion','AutoExposure','ScreenSpaceReflections') and d:
            n=struct.unpack_from('<i',d,28)[0]; b=32+(n+3&~3); w=struct.unpack_from('<%di'%((len(d)-b)//4),d,b); print(k,f,d[32:32+n].decode(),'active',w[0],'enabled(override,value)',w[1:3],'next',w[3:7])
