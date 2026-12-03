import ilmp, struct
mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 4)
for (r, c) in ((385, 97), (385, 96)):
    d = ts.load(r, c)
    if not d:
        print(r, c, "empty"); continue
    strs, feats = ilmp.decode(d, ts.quant)
    hist = {}
    pts = {}
    for f in feats:
        t = f[0]
        hist[t] = hist.get(t, 0) + 1
        pts[t] = pts.get(t, 0) + len(f[5])
    print("tile", r, c, "feats", len(feats))
    for t in sorted(hist):
        print("   type %2d  n=%-4d pts=%d" % (t, hist[t], pts[t]))
