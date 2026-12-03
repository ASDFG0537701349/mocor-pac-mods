import ilmp
mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 4)
lat, lon = 31876800, 35213400
r = (lat - ts.oLat) // ts.tile
c = (lon - ts.oLon) // ts.tile
print("tile", r, c, "POLY_MAX 512")
for rr in range(r - 1, r + 2):
    for cc in range(c - 1, c + 2):
        d = ts.load(rr, cc)
        if not d:
            continue
        s, f = ilmp.decode(d, ts.quant)
        for typ, sub, fl, a, b, pts in f:
            if len(pts) > 512:
                print("  tile(%d,%d) type %d npts %d  -> stride %d"
                      % (rr, cc, typ, len(pts), (len(pts) + 511) // 512))
