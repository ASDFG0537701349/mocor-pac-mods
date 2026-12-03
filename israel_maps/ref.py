import sys
import ilmp, render
mf = ilmp.MapFile(ilmp.P)
sid = int(sys.argv[1]); zpt = int(sys.argv[2]); out = sys.argv[3]
lat = int(float(sys.argv[4]) * 1e6) if len(sys.argv) > 4 else 32085300
lon = int(float(sys.argv[5]) * 1e6) if len(sys.argv) > 5 else 34781800
render.render(mf, lat, lon, sid=sid, zoom_px_per_tile=zpt, out=out, zclass=12)
