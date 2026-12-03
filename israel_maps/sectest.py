import ilmp
mf = ilmp.MapFile(ilmp.P)
lat, lon = 32085300, 34781800
for sid in (1, 2, 3, 4, 6, 7):
    ts = ilmp.TileSet(mf, sid)
    r = (lat - ts.oLat) // ts.tile
    c = (lon - ts.oLon) // ts.tile
    tot = 0; tiles = 0
    for rr in range(max(0, r - 1), min(ts.rows, r + 2)):
        for cc in range(max(0, c - 1), min(ts.cols, c + 2)):
            d = ts.load(rr, cc)
            if not d:
                continue
            try:
                s, f = ilmp.decode(d, ts.quant)
            except Exception:
                continue
            tiles += 1
            tot += len(f)
    print("sec %d tile %d row %d col %d -> %d tiles, %d features nearby" %
          (sid, ts.tile, r, c, tiles, tot))
