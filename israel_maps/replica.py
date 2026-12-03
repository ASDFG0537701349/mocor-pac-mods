"""Replicate maps_ui.c's streaming decode and compare with ilmp.decode."""
import ilmp, struct

mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 3)
r, c = 33, 12
data = ts.load(r, c)
print("tile bytes", len(data))

# ---- reference
strs_ref, feats_ref = ilmp.decode(data, ts.quant)
print("ref: %d strings, %d features" % (len(strs_ref), len(feats_ref)))

# ---- C replica
class R:
    def __init__(self, b): self.b = b; self.p = 0
    def u8(self):
        if self.p >= len(self.b): return -1
        v = self.b[self.p]; self.p += 1; return v
    def vint(self):
        v = 0; sh = 0
        while True:
            b = self.u8()
            if b < 0: return v
            v |= (b & 0x7F) << sh
            sh += 7
            if sh > 28 or not (b & 0x80): break
        return v
    def zz(self):
        v = self.vint()
        return (v >> 1) ^ (-(v & 1))

rd = R(data)
nstr = rd.vint()
print("C: nstr", nstr, "ref", len(strs_ref))
for i in range(nstr):
    ln = rd.vint()
    rd.p += ln
nf = rd.vint()
print("C: nfeat", nf)
POLY_MAX = 512
bad = 0
for f in range(min(nf, 40)):
    t = rd.u8(); sub = rd.u8(); fl = rd.u8()
    if fl & 1: rd.vint()
    if fl & 2: rd.vint()
    npts = rd.vint()
    stride = 1 if npts <= POLY_MAX else (npts + POLY_MAX - 1) // POLY_MAX
    cnt = 0; nxt = 0
    for i in range(npts):
        rd.zz(); rd.zz()
        if i == nxt or i + 1 == npts:
            if i == nxt: nxt += stride
            cnt += 1
    ref = feats_ref[f] if f < len(feats_ref) else None
    same = ref is not None and ref[0] == t and len(ref[5]) == npts
    if not same: bad += 1
    print("f%-3d type=%-3d npts=%-6d cnt=%-4d ref_type=%-3s ref_npts=%s %s" %
          (f, t, npts, cnt, ref[0] if ref else "-", len(ref[5]) if ref else "-",
           "" if same else "  <<< MISMATCH"))
print("mismatches in first 40:", bad)
