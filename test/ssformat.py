"""An independent reader of docs/FORMAT.md, used to check what SetupSync wrote."""
import os, struct, zlib

class Bad(Exception): pass

class R:
    def __init__(s, b): s.b, s.p = b, 0
    def take(s, n):
        if s.p + n > len(s.b): raise Bad('short')
        s.p += n; return s.b[s.p-n:s.p]
    def u8(s): return s.take(1)[0]
    def u16(s): return struct.unpack('>H', s.take(2))[0]
    def u32(s): return struct.unpack('>I', s.take(4))[0]
    def str(s): return s.take(s.u16()).decode('latin-1')

def catalog(path):
    b = open(path, 'rb').read(); r = R(b)
    if r.take(4) != b'SSKC' or r.u16() != 1: raise Bad('magic')
    h = dict(kind=chr(r.u8())); r.u8()
    h['rev'] = r.u32(); h['date'] = (r.u32(), r.u32(), r.u32()); h['machine'] = r.str()
    recs = []
    while b[r.p:r.p+4] != b'SSKZ':
        e = dict(type=r.u8(), flags=r.u8(), path=r.str(), size=r.u32(), prot=r.u32(),
                 date=(r.u32(), r.u32(), r.u32()), crc=r.u32(), comment=r.str(), link=r.str(),
                 rev=r.u32(), vol=r.u16(), off=r.u32())
        if not 1 <= e['type'] <= 5: raise Bad('type')
        recs.append(e)
    r.take(4)
    if r.u32() != len(recs): raise Bad('count')
    want = zlib.crc32(b[:r.p])
    if r.u32() != want or r.p != len(b): raise Bad('crc')
    return h, recs

def data(master, e):
    """The contents of one file record."""
    if not e['size']: return b''
    b = open(os.path.join(master, 'Revs', 'r%06d-F.%03d' % (e['rev'], e['vol'])), 'rb').read()
    if b[:4] != b'ABKV': raise Bad('volume')
    r = R(b); r.p = e['off']
    if r.take(4) != b'ABKE': raise Bad('entry')
    r.take(28)
    if r.str() != e['path']: raise Bad('path')
    out = b''
    while True:
        n, raw = r.u32(), r.u32()
        if not n and not raw: break
        if n >> 31:                                   # the test packer: RLE1, (count, byte)...
            p = r.take(n & 0x7fffffff)
            c = b''.join(bytes([p[i+1]]) * p[i] for i in range(4, len(p) - 1, 2))
        else: c = r.take(n)
        if len(c) != raw: raise Bad('chunk')
        out += c
    if r.u32() != len(out) or r.u32() != zlib.crc32(out) or r.u32(): raise Bad('trailer')
    return out
