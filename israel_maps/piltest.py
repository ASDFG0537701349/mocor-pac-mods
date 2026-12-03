import ilmp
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
        poly = [((ox + px * ts.quant - lon) * z + W / 2,
                 160 - (oy + py * ts.quant - lat) * z) for (px, py) in feat[5]]
        break

img = Image.new("L", (W, H), 0)
dr = ImageDraw.Draw(img)
dr.polygon(poly, fill=255)          # float coords, PIL rasterizer
img.crop((95, 150, 200, 280)).resize((105 * 6, 130 * 6), Image.NEAREST).save("crop_pil.png")
print("saved crop_pil.png, npts", len(poly))
