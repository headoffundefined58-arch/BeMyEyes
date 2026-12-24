import struct, sys
def load(path):
    d = open(path,'rb').read()
    off = 0
    fmt, = struct.unpack_from('<i', d, off); off += 4
    ver = struct.unpack_from('<4i', d, off); off += 16
    namelen, = struct.unpack_from('<i', d, off); off += 4
    name = d[off:off+namelen]; off += namelen
    psize, = struct.unpack_from('<i', d, off); off += 4
    count, = struct.unpack_from('<i', d, off); off += 4
    assert fmt == 2, fmt
    m = {}
    prevID = 0; prevOff = 0
    def rd(fmt_):
        nonlocal off
        v, = struct.unpack_from(fmt_, d, off); off += struct.calcsize(fmt_); return v
    for _ in range(count):
        t = rd('<B'); lo = t & 0xF; hi = t >> 4
        if lo == 0: id_ = rd('<Q')
        elif lo == 1: id_ = prevID + 1
        elif lo == 2: id_ = prevID + rd('<B')
        elif lo == 3: id_ = prevID - rd('<B')
        elif lo == 4: id_ = prevID + rd('<H')
        elif lo == 5: id_ = prevID - rd('<H')
        elif lo == 6: id_ = rd('<H')
        elif lo == 7: id_ = rd('<I')
        else: raise ValueError(lo)
        tmp = prevOff // psize if (hi & 8) else prevOff
        h = hi & 7
        if h == 0: o = rd('<Q')
        elif h == 1: o = tmp + 1
        elif h == 2: o = tmp + rd('<B')
        elif h == 3: o = tmp - rd('<B')
        elif h == 4: o = tmp + rd('<H')
        elif h == 5: o = tmp - rd('<H')
        elif h == 6: o = rd('<H')
        elif h == 7: o = rd('<I')
        else: raise ValueError(h)
        if hi & 8: o *= psize
        m[id_] = o; prevID = id_; prevOff = o
    return m
if __name__ == '__main__':
    m = load(sys.argv[1])
    print(len(m), 'ids')
    for i in sys.argv[2:]:
        print(i, hex(m.get(int(i), 0)))
