import ilmp
mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 4)
lat, lon = 31876800, 35213400
W = 240
zpt = 333.0
z = zpt / ts.tile
r0 = int((lat - ts.oLat) // ts.tile) - 1
r1 = int((lat - ts.oLat) // ts.tile) + 1
c0 = int((lon - ts.oLon) // ts.tile) - 1
c1 = int((lon - ts.oLon) // ts.tile) + 1

def sx(v): return (v - lon) * z + W / 2
def sy(v): return 160 - (v - lat) * z

GREENS = (20, 21, 22, 26)
found = []
for r in range(max(0, r0), min(ts.rows, r1 + 1)):
    for c in range(max(0, c0), min(ts.cols, c1 + 1)):
        d = ts.load(r, c)
        if not d: continue
        s, f = ilmp.decode(d, ts.quant)
        oy = ts.oLat + r * ts.tile
        ox = ts.oLon + c * ts.tile
        for feat in f:
            if feat[0] not in GREENS: continue
            P = [(sx(ox + px * ts.quant), sy(oy + py * ts.quant)) for (px, py) in feat[5]]
            if len(P) < 3: continue
            xs = [p[0] for p in P]; ys = [p[1] for p in P]
            if max(xs) < 0 or min(xs) > W or max(ys) < 40 or min(ys) > 296:
                continue
            found.append((len(P), feat[0], r, c, min(xs), max(xs), min(ys), max(ys)))
for n, t, r, c, x0, x1, y0, y1 in found:
    print("type %2d tile(%d,%d) npts %-4d x[%6.1f..%6.1f] y[%6.1f..%6.1f]" % (t, r, c, n, x0, x1, y0, y1))
