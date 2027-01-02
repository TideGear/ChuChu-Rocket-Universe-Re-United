import sys,glob,os,re,collections,time; sys.path.insert(0,'tools')
from concurrent.futures import ProcessPoolExecutor
import msl2hlsl as M, dxc
def job(f):
    s=open(f).read(); nm=s.split('\n')[0]
    try:
        p=M.Program(s); link=sorted(p.varyings.items()); h=p.hlsl(link)
        c,m=dxc.compile(h,'vs_5_0' if p.vertex else 'ps_5_0')
    except M.Bad as e: return f,nm,None,'BAD '+str(e),''
    except Exception as e: import traceback; return f,nm,None,'EXC '+traceback.format_exc()[-300:],''
    if c is None: os.makedirs('work/hlslfail',exist_ok=True); open('work/hlslfail/'+os.path.basename(f)[:-6]+'.hlsl','w').write(h)
    return f,nm,c,m,h
if __name__=='__main__':
    t=time.time(); fs=sorted(glob.glob(os.path.join(os.getenv('CCR_MSL','work/msl'),'*.metal')),key=os.path.getsize,reverse=True); ok=0; err=collections.defaultdict(list); w=collections.Counter()
    with ProcessPoolExecutor(14) as ex:
        for f,nm,c,m,h in ex.map(job,fs,chunksize=4):
            if c: ok+=1; w.update(set(re.findall(r'warning (X\d+: [^\n]*)',m)))
            else: err[re.sub(r'\d+','N',(re.findall(r'error [^\n]*',m) or [m])[0])[:150]].append((os.path.basename(f),nm,(re.findall(r'[^\n]*error[^\n]*',m) or [''])[0][:200]))
    print('ok',ok,'of',len(fs),'%.1fs'%(time.time()-t))
    for k,v in sorted(err.items(),key=lambda x:-len(x[1]))[:25]: print(len(v),k,'|',v[0])
    for k,v in w.most_common(12): print('W',v,k[:160])
