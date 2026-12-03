import ilmp
from PIL import Image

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
    if feat[0] != 21 or len(feat[5]) != 41:
        continue
    poly = [(int((ox + px * ts.quant - lon) * z + W / 2),
             int(160 - (oy + py * ts.quant - lat) * z)) for (px, py) in feat[5]]
    break
assert poly, "not found"
print("poly", len(poly), "points")
print(poly[:12])

# ---- replicate fill_poly: edge table, 16.16, one division per edge
def fill(poly, W, H):
    img = Image.new("L", (W, H), 0)
    px = img.load()
    n = len(poly)
    edges = []
    for i in range(n):
        x0, y0 = poly[i]
        x1, y1 = poly[(i + 1) % n]
        if y0 == y1:
            continue
        if y0 > y1:
            y0, y1, x0, x1 = y1, y0, x1, x0
        x0 = max(-20000, min(20000, x0))
        x1 = max(-20000, min(20000, x1))
        dx = ((x1 - x0) << 16) // (y1 - y0)
        edges.append((y0, y1, x0 << 16, dx))
    for y in range(H):
        xs = []
        for (y0, y1, xi, dx) in edges:
            if y < y0 or y >= y1:
                continue
            x = (xi + (((y - y0) * dx) >> 16)) >> 16
            xs.append(x)
        xs.sort()
        for i in range(0, len(xs) - 1, 2):
            a, b = xs[i], xs[i + 1]
            for x in range(max(0, a), min(W - 1, b) + 1):
                px[x, y] = 255
    return img

img = fill(poly, W, H)
img.crop((95, 150, 200, 280)).resize((105 * 6, 130 * 6), Image.NEAREST).save("crop_replica.png")
print("saved crop_replica.png")
