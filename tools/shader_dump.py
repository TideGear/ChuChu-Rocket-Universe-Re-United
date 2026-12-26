import sys, struct, UnityPy, lz4.block, json
from UnityPy.streams import EndianBinaryReader
R = 'work/dmg/Chu Chu Rocket Universe.app/Contents/Resources/Data/'
def find(path, name):
    env = UnityPy.load(R + path)
    for o in env.objects:
        if o.type.name == 'Shader':
            t = o.read_typetree()
            if t['m_ParsedForm']['m_Name'] == name: return t
def blobs(t):
    out = []; cb = bytes(t['compressedBlob'])
    off, cl, dl = t['offsets'], t['compressedLengths'], t['decompressedLengths']
    for i, p in enumerate(t['platforms']):
        o, c, d = (off[i], cl[i], dl[i]) if not isinstance(off[i], list) else (off[i][0], cl[i][0], dl[i][0])
        out.append((p, lz4.block.decompress(cb[o:o+c], uncompressed_size=d)))
    return out
if __name__ == '__main__':
    t = find(sys.argv[1], sys.argv[2])
    c = dict(t); c['compressedBlob'] = len(c['compressedBlob'])
    s = json.dumps(c, indent=1, default=str)
    if len(sys.argv) > 3: print(s[:int(sys.argv[3])])
    for p, b in blobs(t):
        n = struct.unpack_from('<i', b, 0)[0]; print('PLATFORM', p, 'len', len(b), 'subprograms', n)
        for i in range(min(n, 4)):
            o, l = struct.unpack_from('<ii', b, 4 + 8 * i); print('--- sub', i, o, l); print(b[o:o+l][:4200])
