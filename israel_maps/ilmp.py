import os, struct, sys

P = os.path.expanduser('~/Downloads/israel.map')

class MapFile:
    def __init__(self, path):
        self.f = open(path, 'rb')
        h = self.f.read(8 + 8 * 9)
        assert h[:4] == b'ILMP', h[:4]
        self.ver = struct.unpack('>H', h[4:6])[0]
        nsec = struct.unpack('>H', h[6:8])[0]
        self.sec = {}
        for i in range(nsec):
            e = h[8 + i * 9:8 + (i + 1) * 9]
            sid = e[0]
            off = struct.unpack('>I', e[1:5])[0]
            ln = struct.unpack('>I', e[5:9])[0]
            self.sec[sid] = (off, ln)
        self.size = os.path.getsize(path)

    def read(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def meta(self):
        off, ln = self.sec[8]
        return self.read(off, ln).decode('utf-8', 'replace')


def s32(b, i):
    return struct.unpack_from('>i', b, i)[0]

def u16(b, i):
    return struct.unpack_from('>H', b, i)[0]


class TileSet:
    def __init__(self, mf, sid):
        self.mf = mf
        self.sid = sid
        self.base, _ = mf.sec[sid]
        hdr = mf.read(self.base, 17)
        self.oLat = s32(hdr, 0)
        self.oLon = s32(hdr, 4)
        self.tile = s32(hdr, 8)
        self.cols = u16(hdr, 12)
        self.rows = u16(hdr, 14)
        self.quant = hdr[16] & 0xFF
        tab = mf.read(self.base + 17, self.rows * 6)
        self.rowOff = [0] * self.rows
        self.rowCnt = [0] * self.rows
        for r in range(self.rows):
            self.rowOff[r] = s32(tab, r * 6)
            self.rowCnt[r] = u16(tab, r * 6 + 4)
        self.rowCol = [None] * self.rows
        self.rowPos = [None] * self.rows
        self.rowLen = [None] * self.rows
        self.pos = 0
        self.len = 0

    def find(self, r, c):
        if r < 0 or c < 0 or r >= self.rows or c >= self.cols:
            return False
        if self.rowCnt[r] == 0:
            return False
        if self.rowCol[r] is None:
            cnt = self.rowCnt[r]
            buf = self.mf.read(self.base + self.rowOff[r], cnt * 10)
            cols = [0] * cnt; pos = [0] * cnt; ln = [0] * cnt
            for i in range(cnt):
                cols[i] = u16(buf, i * 10)
                pos[i] = s32(buf, i * 10 + 2)
                ln[i] = s32(buf, i * 10 + 6)
            self.rowCol[r] = cols; self.rowPos[r] = pos; self.rowLen[r] = ln
        cols = self.rowCol[r]
        lo, hi = 0, len(cols) - 1
        while lo <= hi:
            mid = (lo + hi) // 2
            if cols[mid] < c:
                lo = mid + 1
            elif cols[mid] > c:
                hi = mid - 1
            else:
                self.pos = self.rowPos[r][mid]
                self.len = self.rowLen[r][mid]
                return True
        return False

    def load(self, r, c):
        if not self.find(r, c):
            return None
        return self.mf.read(self.base + self.pos, self.len)


def vint(d, p):
    val = 0; shift = 0
    while True:
        b = d[p[0]]; p[0] += 1
        val |= (b & 0x7F) << shift
        shift += 7
        if not (b & 0x80):
            return val

def zz(d, p):
    v = vint(d, p)
    return (v >> 1) ^ -(v & 1)

def decode(d, quant):
    p = [0]
    n = len(d)
    def vint():
        val = 0; shift = 0
        while True:
            if p[0] >= n:
                raise IndexError
            b = d[p[0]]; p[0] += 1
            val |= (b & 0x7F) << shift
            shift += 7
            if not (b & 0x80):
                return val
    nlayers = vint()
    strs = []
    try:
        for _ in range(nlayers):
            ln = vint()
            strs.append(d[p[0]:p[0] + ln].decode('utf-8', 'replace'))
            p[0] += ln
            if p[0] > n:
                raise IndexError
        nf = vint()
    except IndexError:
        return strs, []
    feats = []
    try:
        for _ in range(nf):
            typ = d[p[0]]; sub = d[p[0] + 1]; fl = d[p[0] + 2]
            p[0] += 3
            name = strs[vint()] if (fl & 1) else None
            ref = strs[vint()] if (fl & 2) else None
            npts = vint()
            x = 0; y = 0; pts = []
            for _ in range(npts):
                x += zz(d, p); y += zz(d, p)
                pts.append((x, y))
            feats.append((typ, sub, fl, name, ref, pts))
    except (IndexError, ValueError):
        pass
    return strs, feats


if __name__ == '__main__':
    mf = MapFile(P)
    print('meta:', mf.meta())
    for sid in sorted(mf.sec):
        if sid == 8:
            continue
        try:
            ts = TileSet(mf, sid)
            print('sec %d: tile=%d cols=%d rows=%d quant=%d oLat=%d oLon=%d' %
                  (sid, ts.tile, ts.cols, ts.rows, ts.quant, ts.oLat, ts.oLon))
        except Exception as e:
            print('sec %d: not tileset (%s)' % (sid, e))
