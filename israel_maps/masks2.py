import ilmp, math, pickle
from PIL import Image, ImageDraw

mf = ilmp.MapFile(ilmp.P)
ts = ilmp.TileSet(mf, 4)
lat, lon = 31876800, 35213400
W, H = 240, 320
z = 333.0 / ts.tile
r = int((lat - ts.oLat) // ts.tile)
c = int((lon - ts.oLon) // ts.tile)
d = ts.load(r, c)
s, f = ilmp.decode(d, ts.quant)
oy = ts.oLat + r * ts.tile
ox = ts.oLon + c * ts.tile

poly = None
for feat in f:
    if feat[0] == 21 and len(feat[5]) == 41:
        poly = [((ox + px * ts.quant - lon) * z + W / 2, 160 - (oy + py * ts.quant - lat) * z)
                for (px, py) in feat[5]]
        break

pts = [(int(round(x)), int(round(y))) for (x, y) in poly]

def fill_scanline(pts, W, H):
    n = len(pts)
    grid = [[False] * W for _ in range(H)]
    edges = []
    for i in range(n):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % n]
        if y0 == y1: continue
        if y0 > y1: y0, y1, x0, x1 = y1, y0, x1, x0
        edges.append((y0, y1, x0, x1))
    ymax = max(e[1] for e in edges)
    for y in range(0, min(ymax, H - 1) + 1):
        xs = []
        for (y0, y1, x0, x1) in edges:
            if y < y0 or y >= y1: continue
            x = x0 + (x1 - x0) * (y - y0) // (y1 - y0)
            xs.append(x)
        xs.sort()
        for i in range(0, len(xs) - 1, 2):
            a, b = xs[i], xs[i + 1]
            for x in range(max(0, int(a)), min(W - 1, int(b)) + 1):
                grid[y][x] = True
    return grid

g = fill_scanline(pts, W, H)
img = Image.new("L", (W, H), 0)
img.putdata([255 if g[y][x] else 0 for y in range(H) for x in range(W)])
a = img.crop((95, 150, 200, 280))
print("scanline mask size", a.size)
pa, size = a.load(), a.size
cnt = sum(1 for y in range(size[1]) for x in range(size[0]) if pa[x, y])
print("scanline mask pixels:", cnt)

img2 = Image.new("L", (W, H), 0)
dr = ImageDraw.Draw(img2)
dr.polygon([(x, y) for (x, y) in pts], fill=255)
b = img2.crop((95, 150, 200, 280))
pb, size2 = b.load(), b.size
cnt2 = sum(1 for y in range(size2[1]) for x in range(size2[0]) if pb[x, y])
print("PIL mask pixels:", cnt2)
pickle.dump((g, size), open("grid.pkl", "wb"))
