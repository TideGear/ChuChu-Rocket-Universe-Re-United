import UnityPy,struct,re,sys
S='work/dmg/Chu Chu Rocket Universe.app/Contents/Resources/Data/sharedassets0.assets'
gi={}; on=False
for l in open('work/dump/dump.cs',encoding='utf-8',errors='replace'):
    if l.startswith('public enum GameInput '): on=True
    elif on and l.startswith('}'): break
    elif on:
        m=re.search(r'const GameInput (\w+) = (-?\d+);',l)
        if m: gi[int(m[2])]=m[1]
kc={8:'Backspace',9:'Tab',13:'Return',27:'Escape',32:'Space',271:'KeypadEnter',273:'Up',274:'Down',275:'Right',276:'Left',303:'RShift',304:'LShift',305:'RCtrl',306:'LCtrl',307:'RAlt',308:'LAlt',309:'RCmd',310:'LCmd',323:'Mouse0',324:'Mouse1',325:'Mouse2',**{i:chr(i) for i in range(33,127)},**{330+i:'JoyAny%d'%i for i in range(20)}}
for o in UnityPy.load(S).objects:
    if o.type.name!='MonoBehaviour': continue
    d=o.get_raw_data(); n=struct.unpack_from('<i',d,28)[0]
    if not(0<n<60): continue
    nm=d[32:32+n]
    if b'Binding' not in nm: continue
    print('==',nm.decode(),o.path_id,len(d)); b=32+(n+3&~3); w=[struct.unpack_from('<i',d,i)[0] for i in range(b,len(d)-3,4)]
    if len(sys.argv)>1 and sys.argv[1].encode() in nm:
        out=[]
        for i,v in enumerate(w):
            if v in gi: out.append('\n%s:'%gi[v])
            else: out.append(kc.get(v,str(v)) if v>7 else str(v))
        print(' '.join(out)[:7000])
