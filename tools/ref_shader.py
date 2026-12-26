import UnityPy, struct, lz4.block, sys, json
p='work/editor/Editor/Data/PlaybackEngines/windowsstandalonesupport/Variations/win64_nondevelopment_mono/Data/Resources/unity default resources'
env=UnityPy.load(p)
def rd(b,x): return struct.unpack_from('<i',b,x)[0]
def tail(e, x):
    print('   tail', e[x:].hex() if len(e)-x<60 else '', len(e)-x)
    sm,n=struct.unpack_from('<ii',e,x); x+=8; print('   sourceMap',hex(sm),'binds',[struct.unpack_from('<ii',e,x+8*i) for i in range(n)]); x+=8*n
    ng=rd(e,x); x+=4
    def st(x): l=rd(e,x); return e[x+4:x+4+l].decode(), x+4+(l+3&~3)
    def params(x):
        c=rd(e,x); x+=4; o=[]
        for _ in range(c):
            nm,x=st(x); v=struct.unpack_from('<6i',e,x); x+=24; o.append((nm,)+v)
        return o,x
    for g in range(ng):
        nm,x=st(x); sz=rd(e,x); x+=4; ps,x=params(x); ns=rd(e,x); x+=4; ss=[]
        for _ in range(ns):
            sn,x=st(x); idx,asz,ssz=struct.unpack_from('<3i',e,x); x+=12; sp,x=params(x); ss.append((sn,idx,asz,ssz,sp))
        print('   GROUP',repr(nm),sz,ps,ss)
    nb=rd(e,x); x+=4
    for _ in range(nb):
        nm,x=st(x); ty,idx=struct.unpack_from('<ii',e,x); x+=8; ex=[]
        if ty==0: ex=struct.unpack_from('<ii',e,x); x+=8 
        elif ty in(1,2,3): ex=struct.unpack_from('<i',e,x); x+=4
        elif ty==4: ex=struct.unpack_from('<i',e,x); x+=4
        print('   BIND',nm,'type',ty,'idx',idx,ex)
    print('   left', e[x:].hex())
want=sys.argv[1]
for o in env.objects:
    if o.type.name!='Shader': continue
    t=o.read_typetree(); pf=t['m_ParsedForm']
    if pf['m_Name']!=want: continue
    print({k:(v if k!='compressedBlob' else len(v)) for k,v in t.items() if k!='m_ParsedForm'})
    print('parsed keys', list(pf), 'sub', {k:(v if k!='m_Passes' else len(v)) for k,v in pf['m_SubShaders'][0].items()})
    ps=pf['m_SubShaders'][0]['m_Passes'][0]; print('pass keys', {k:(v if k not in('m_State','progVertex','progFragment','progGeometry','progHull','progDomain') else '...') for k,v in ps.items()})
    for k in('progVertex','progFragment'):
        for sp in ps[k]['m_SubPrograms']: print(k, json.dumps(sp))
    for i,pl in enumerate(t['platforms']):
        if pl not in(4,14): continue
        b=lz4.block.decompress(bytes(t['compressedBlob'])[t['offsets'][i]:t['offsets'][i]+t['compressedLengths'][i]],uncompressed_size=t['decompressedLengths'][i]); n=rd(b,0); print('=== PLATFORM',pl,'n',n,'toc',[struct.unpack_from('<ii',b,4+8*k) for k in range(n)],'len',len(b))
        for k in range(n):
            q,l=struct.unpack_from('<ii',b,4+8*k); e=b[q:q+l]; hd=struct.unpack_from('<6i',e,0); x=24; nk=rd(e,x); x+=4; kw=[]
            for _ in range(nk): s=rd(e,x); kw.append(e[x+4:x+4+s]); x+=4+(s+3&~3)
            cl=rd(e,x); c=e[x+4:x+4+cl]; x+=4+(cl+3&~3); i0=c.find(b'DXBC' if pl==4 else b'#include'); print(' sub',k,'hdr',hd,'kw',kw,'code',cl,'prefix',c[:i0].hex(),'pad',e[x-(cl+3&~3)+cl:x].hex())
            if pl==4 and i0>=0:
                nc=struct.unpack_from('<I',c,i0+28)[0]; print('   DXBC chunks',[c[i0+struct.unpack_from('<I',c,i0+32+4*z)[0]:][:4] for z in range(nc)], 'size', struct.unpack_from('<I',c,i0+24)[0], len(c)-i0)
                open('work/t/ref_%d.dxbc'%k,'wb').write(c[i0:])
            tail(e,x)
