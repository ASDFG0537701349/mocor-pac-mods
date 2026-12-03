import os, sys, math
from PIL import Image, ImageDraw
import ilmp

AREA_ORDER = [25, 26, 21, 22, 20]
AREA_COL = [15457256, 11193263, 13495216, 11391390, 11195359]
ROAD_FILL = [15241890, 16364188, 16570020, 16251583, 16777215, 16777215, 15592941, 16777215, 12159566, 15302766]
ROAD_EDGE = [12734059, 13137754, 12094028, 10395740, 11774626, 11774626, 11774626, 12432813, 12159566, 15302766]
ROAD_W = [[2,1,1,0,0,0,0,0,0,0],[2,2,1,0,0,0,0,0,0,0],[2,2,1,1,0,0,0,0,0,0],[2,2,2,1,1,0,0,0,0,0],
          [3,2,2,1,1,0,0,0,0,0],[3,3,2,2,1,1,1,0,0,0],[4,4,3,3,2,1,1,1,0,0],[5,5,4,4,3,2,2,1,1,0],
          [6,6,5,5,4,3,3,1,1,0],[8,8,7,6,5,4,4,2,1,1],[10,10,9,8,7,6,5,3,2,1],[13,13,12,11,10,9,7,4,2,2],[18,18,16,15,14,12,10,6,3,2]]
ZMAX = len(ROAD_W) - 1

def rgb(c):
    return ((c >> 16) & 255, (c >> 8) & 255, c & 255)

LAND = (246, 244, 236)
WATER = (0x9a, 0xa6, 0xbb)
BUILD = (0xd8, 0xd4, 0xcc)
BUILD_EDGE = (0xb0, 0xac, 0xa4)
LINE = (0x9c, 0x9a, 0x96)

def render(mf, lat, lon, W=240, H=320, sid=4, zoom_px_per_tile=240, out='view.png', zclass=8):
    ts = ilmp.TileSet(mf, sid)
    z = zoom_px_per_tile / ts.tile          # pixels per unit(1e-6 deg)
    # tiles covering viewport
    r0 = int((lat - ts.oLat) // ts.tile) - 2
    r1 = int((lat - ts.oLat) // ts.tile) + 2
    c0 = int((lon - ts.oLon) // ts.tile) - 2
    c1 = int((lon - ts.oLon) // ts.tile) + 2

    def sx(v):
        return (v - lon) * z + W / 2

    def sy(v):
        return H / 2 - (v - lat) * z

    tiles = []
    for r in range(max(0, r0), min(ts.rows, r1 + 1)):
        for c in range(max(0, c0), min(ts.cols, c1 + 1)):
            d = ts.load(r, c)
            if not d:
                continue
            try:
                strs, feats = ilmp.decode(d, ts.quant)
            except Exception:
                continue
            # origin of this tile
            oy = ts.oLat + r * ts.tile
            ox = ts.oLon + c * ts.tile
            pts = []
            for f in feats:
                typ = f[0]
                if not f[5]:
                    continue
                P = [(sx(ox + px * ts.quant), sy(oy + py * ts.quant)) for (px, py) in f[5]]
                pts.append((typ, P, f[3]))
            tiles.append(pts)

    img = Image.new('RGB', (W, H), LAND)
    dr = ImageDraw.Draw(img)

    def draw_pass(types, color, width, close):
        for pts in tiles:
            for typ, P, nm in pts:
                if typ not in types:
                    continue
                if close and len(P) >= 3:
                    dr.polygon(P, fill=color)
                elif len(P) >= 2:
                    dr.line(P, fill=color, width=width)

    # water + areas
    draw_pass({14, 15}, WATER, 1, True)
    for i, t in enumerate(AREA_ORDER):
        draw_pass({t}, rgb(AREA_COL[i]), 1, True)
    # buildings
    draw_pass({32}, BUILD, 1, True)
    # roads from minor to major
    for cls in range(9, -1, -1):
        w = ROAD_W[min(zclass, ZMAX)][cls]
        if not w:
            continue
        t = cls + 1
        draw_pass({t}, rgb(ROAD_EDGE[cls]), w + 1, False)
        draw_pass({t}, rgb(ROAD_FILL[cls]), w, False)
    # other lines
    draw_pass(set(range(11, 20)) | {23, 24, 27, 28, 29, 30, 31}, LINE, 1, False)

    # marker
    dr.ellipse([W/2-4, H/2-4, W/2+4, H/2+4], outline=(200, 40, 40), width=2)
    img.save(out)
    print('saved', out)

if __name__ == '__main__':
    mf = ilmp.MapFile(ilmp.P)
    lat = int(float(sys.argv[1]) * 1e6) if len(sys.argv) > 1 else 32085300
    lon = int(float(sys.argv[2]) * 1e6) if len(sys.argv) > 2 else 34781800
    sid = int(sys.argv[3]) if len(sys.argv) > 3 else 4
    out = sys.argv[4] if len(sys.argv) > 4 else 'view.png'
    render(mf, lat, lon, sid=sid, out=out)
