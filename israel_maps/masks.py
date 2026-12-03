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

GREEN = (0xAD, 0xD4, 0x9E)

def mask_pil(pts, key):
    img = Image.new("L", (W, H), 0)
    dr = ImageDraw.Draw(img)
    dr.polygon([(int(x), int(y)) for (x, y) in pts], fill=255)
    a = img.crop((95, 150, 200, 280))
    return a.load(), a.size

def mask_full():
    # replicate even-odd scanline fill of ONE ring
    return None

full = poly
m1 = mask_pil(full, "full")
ring_pts = [(int(x), int(y)) for (x, y) in full]
p2 = mask_pil(ring_pts, "ring")
p1 = mask_pil(full, "full2")

# compare via pixel data
def pix(m):
    p, size = m
    return [p[x, y] for y in range(size[1]) for x in range(size[0])]
a = pix(p1); b = pix(p2)
diff = [i for i in range(len(a)) if a[i] != b[i]]
print("full-list mask pixels:", len(a), "differing from single-ring version:", len(diff))
print("sample diffs:", diff[:20])
pickle.dump((a, b), open("masks.pkl", "wb"))
