import ilmp
mf = ilmp.MapFile(ilmp.P)
for sid, r, c in ((2, 6, 1), (3, 49, 12), (4, 385, 97)):
    ts = ilmp.TileSet(mf, sid)
    d = ts.load(r, c)
    if not d:
        print(sid, r, c, "empty"); continue
    s, f = ilmp.decode(d, ts.quant)
    big = sorted(((len(x[5]), x[0]) for x in f), reverse=True)[:8]
    print("sec%d tile(%d,%d): %d feats, biggest (npts,type): %s" % (sid, r, c, len(f), big))
