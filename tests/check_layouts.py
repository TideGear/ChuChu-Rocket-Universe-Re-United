"""Round-trip every Metal blob entry, list binding kinds, and check that source layouts equal the engine's offset tables."""
import sys,os,struct,collections,UnityPy,lz4.block; sys.path.insert(0,'tools')
from concurrent.futures import ProcessPoolExecutor
import blob as B, msl2hlsl as M
import blob2020
R=os.getenv('CCR_APP', 'work/dmg/Chu Chu Rocket Universe.app/Contents')+'/Resources'
def job(p):
    c=collections.Counter()
    try: env=UnityPy.load(p)
    except Exception: return c
    for o in env.objects:
        if o.type.name!='Shader': continue
        t=o.read_typetree(); n=t['m_ParsedForm']['m_Name']; cb=bytes(t['compressedBlob'])
        c['shader']+=1
        if n=='Hidden/Internal-GUIRoundedRect': c['rounded in '+os.path.basename(p)]+=1
        for i,pl in enumerate(t['platforms']):
            c['platform',pl]+=1
            if isinstance(t['offsets'][i],list):
                offsets, lengths, sizes = (t[key][i] for key in ('offsets','compressedLengths','decompressedLengths'))
                segments = [lz4.block.decompress(cb[o:o+l],uncompressed_size=z) for o,l,z in zip(offsets,lengths,sizes,strict=True)]
                es = blob2020.parse_platform_blobs(cb,offsets,lengths,sizes)
                for k,e in enumerate(es):
                    o,l,s = struct.unpack_from('<3I',segments[0],4+12*k)
                    c['repack same' if blob2020.pack_entry(e)==segments[s][o:o+l] else 'repack DIFF']+=1
            else:
                b=lz4.block.decompress(cb[t['offsets'][i]:t['offsets'][i]+t['compressedLengths'][i]],uncompressed_size=t['decompressedLengths'][i]); es=B.parse(b)
                c['repack same' if sorted(B.pack(e) for e in es)==sorted(b[o:o+l] for o,l in (struct.unpack_from('<2i',b,4+8*k) for k in range(len(es)))) else 'repack DIFF']+=1
            for e in es:
                c['entry']+=1
                for nm,ty,ix,ex in e['binds']:
                    c['bind type',ty,'extra',len(ex), ('sampler -1' if ex[0]==-1 else 'same' if ex[0]==ix else 'differs') if ty==0 else '']+=1
                    if ty not in(0,1): c['bind',ty,nm,ix,tuple(ex)]+=1
                i0=e['code'].find(b'#include')
                if i0<0: c['nosource',n,len(e['code'])]+=1; continue
                try: P=M.Program(e['code'][i0:].rstrip(b'\0').decode()); P.hlsl(sorted(P.varyings.items()))
                except M.Bad as x: c['bad',str(x)[:60]]+=1; continue
                for g,size,ps,ss in e['groups']:
                    if not g: c['anon',size,len(ps),len(ss)]+=1; continue
                    if g not in P.cbuffers: c['group not in source',g]+=1; continue
                    mem,(lay,sz)=P.structs[P.cbuffers[g][0]]; off={x[1].replace('hlslcc_mtx4x4',''):x for x in lay}
                    for q in ps:
                        x=off.get(q[0]); c['param ok' if x and x[3]==q[6] and x[2]==(max(1,q[5])*4 if q[4] else q[5]) else ('param DIFF',n,g,q,x and x[2:4])]+=1
                    for sn,ix,asz,ssz,sp in ss:
                        for q in sp:
                            x=off.get(q[0]); c['sparam ok' if x and x[3]==q[6]-ix else ('sparam DIFF',n,g,q,x and x[2:4])]+=1
                        c['struct size ok' if ssz==sz else ('struct size DIFF',g,sn,ssz,sz)]+=1
                    c['size ok' if (size<=sz<size+16 or ss and size==2*sz) else ('size DIFF',g,size,sz)]+=1
    return c
if __name__=='__main__':
    ps=[os.path.join(d,f) for d,_,fs in os.walk(R) for f in fs if ':' not in f and 'level_definitions' not in d and not f.endswith(('.resS','.dat','.bytes','.icns'))]; T=collections.Counter()
    with ProcessPoolExecutor(14) as ex:
        for c in ex.map(job,sorted(ps,key=os.path.getsize,reverse=True)): T.update(c)
    for k,v in sorted(T.items(),key=lambda x:(str(type(x[0])),-x[1]))[:90]: print(v,k)
