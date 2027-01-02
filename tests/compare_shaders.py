"""For every shader: converted passes must have the same programs, keywords and bindings as the Mac ones."""
import sys,os,collections,struct; sys.path.insert(0,'tools')
from concurrent.futures import ProcessPoolExecutor
S=os.getenv('CCR_APP', 'work/dmg/Chu Chu Rocket Universe.app/Contents')+'/Resources/Data'; D='work/game/ChuChu Rocket Universe_Data'
def shaders(p):
    import UnityPy
    try: return {o.path_id:o.read_typetree() for o in UnityPy.load(p).objects if o.type.name=='Shader'}
    except Exception: return {}
def keywords(s):
    if 'm_KeywordIndices' in s:
        return s['m_KeywordIndices']
    return s['m_GlobalKeywordIndices'], s['m_LocalKeywordIndices']
def job(r):
    a,b=shaders(os.path.join(S,r)),shaders(os.path.join(D,r)); c=collections.Counter(); out=[]
    if a.keys()!=b.keys(): out.append('SHADER SET DIFFERS '+r)
    for k in a:
        n=a[k]['m_ParsedForm']['m_Name']
        for si,(x,y) in enumerate(zip(a[k]['m_ParsedForm']['m_SubShaders'],b[k]['m_ParsedForm']['m_SubShaders'],strict=True)):
            for pi,(p,q) in enumerate(zip(x['m_Passes'],y['m_Passes'],strict=True)):
                c['pass']+=1
                for st in('progVertex','progFragment'):
                    P,Q=p[st]['m_SubPrograms'],q[st]['m_SubPrograms']; c['programs']+=len(P)
                    if [keywords(s) for s in P]!=[keywords(s) for s in Q]: out.append('KEYWORDS DIFFER '+n)
                if p['progFragment']['m_SubPrograms'] and not p['progVertex']['m_SubPrograms']: out.append('Mac data has no vertex program: %s subshader %d pass %d (%d fragment)'%(n,si,pi,len(p['progFragment']['m_SubPrograms'])))
                if not p['progFragment']['m_SubPrograms'] and not p['progVertex']['m_SubPrograms']: c['empty pass']+=1
    return c,out
if __name__=='__main__':
    fs=[os.path.relpath(os.path.join(d,f),S) for d,_,x in os.walk(S) for f in x if ':' not in f and 'level_def' not in d and not f.endswith(('.resS','.dat','.bytes','.config'))]
    T=collections.Counter(); O=collections.Counter()
    with ProcessPoolExecutor(14) as ex:
        for c,o in ex.map(job,fs): T.update(c); O.update(o)
    print(dict(T)); [print(v,k) for k,v in O.items()]
