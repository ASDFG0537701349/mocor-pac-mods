import ilmp, math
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

THR = 30.0
rings = []
cur = [poly[0]]
for p in poly[1:] + [poly[0]]:
    if math.hypot(p[0] - cur[-1][0], p[1] - cur[-1][1]) > THR:
        rings.append(cur); cur = [p]
    else:
        cur.append(p)
rings.append(cur)
print("rings:", len(rings), [len(x) for x in rings])

GREEN = (0xAD, 0xD4, 0x9E)  # approx area colour 22
def fill(rings, W, H, color=255):
    img = Image.new("L", (W, H), 0)
    dr = ImageDraw.Draw(img)
    for ring in rings:
        pts = [(int(x), int(y)) for (x, y) in ring]
        if len(pts) < 3:
            continue
        dr.polygon(pts, fill=color)
    return img

img = fill(rings, W, H)
img.crop((95, 150, 200, 280)).resize((105 * 6, 130 * 6), Image.NEAREST).save("crop_split.png")
print("saved crop_split.png")
