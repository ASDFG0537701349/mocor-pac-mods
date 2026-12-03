import ilmp
mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 4)
lat, lon = 31876800, 35213400
W, H = 240, 320
zpt = 333.0
z = zpt / ts.tile
r0 = int((lat - ts.oLat) // ts.tile) - 1
r1 = int((lat - ts.oLat) // ts.tile) + 1
c0 = int((lon - ts.oLon) // ts.tile) - 1
c1 = int((lon - ts.oLon) // ts.tile) + 1

def sx(v): return (v - lon) * z + W / 2
def sy(v): return H / 2 - (v - lat) * z

best = None
for r in range(max(0, r0), min(ts.rows, r1 + 1)):
    for c in range(max(0, c0), min(ts.cols, c1 + 1)):
        d = ts.load(r, c)
        if not d: continue
        s, f = ilmp.decode(d, ts.quant)
        oy = ts.oLat + r * ts.tile
        ox = ts.oLon + c * ts.tile
        for feat in f:
            typ = feat[0]
            if typ not in (20, 21, 22, 26): continue
            P = [(sx(ox + px * ts.quant), sy(oy + py * ts.quant)) for (px, py) in feat[5]]
            if not P: continue
            xs = [p[0] for p in P]; ys = [p[1] for p in P]
            area = (max(xs) - min(xs)) * (max(ys) - min(ys))
            if best is None or area > best[0]:
                best = (area, typ, r, c, P)

area, typ, r, c, P = best
print("biggest green: type %d tile(%d,%d) npts %d bbox x[%.0f..%.0f] y[%.0f..%.0f]"
      % (typ, r, c, len(P), min(p[0] for p in P), max(p[0] for p in P),
         min(p[1] for p in P), max(p[1] for p in P)))
print("first 40 points (x,y):")
for i, p in enumerate(P[:40]):
    print("  %3d  %7.1f %7.1f" % (i, p[0], p[1]))
# how much do consecutive points move?
import math
d = [math.hypot(P[i+1][0]-P[i][0], P[i+1][1]-P[i][1]) for i in range(len(P)-1)]
print("segment lengths: min %.2f median %.2f max %.2f" % (min(d), sorted(d)[len(d)//2], max(d)))
