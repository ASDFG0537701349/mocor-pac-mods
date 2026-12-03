"""End-to-end: run the maps app out of the built v17 PAC (no overlay).

This is the check that matters for flashing: it proves the bytes inside the
.pac actually open the map, not just the maps.bin we happened to build.
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault, FB

PAC = sys.argv[1] if len(sys.argv) > 1 else \
    r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v17_maps_tools.pac"
SIM = os.path.join(HERE, "simM")
MAP = os.path.expanduser("~/Downloads/israel.map")
CAVE = 0x88EDA000
MENU_ID = 0x000B0D00
emumod.CAVE = CAVE

import shutil
if not os.path.isdir(os.path.join(SIM, "E")):
    os.makedirs(os.path.join(SIM, "E"))
for d in ("E", "D"):
    dst = os.path.join(SIM, d, "israel.map")
    try:
        if not os.path.exists(dst):
            os.link(MAP, dst)
    except OSError:
        try:
            shutil.copyfile(MAP, dst)
        except OSError:
            pass

e = Emu(PAC, SIM, overlay=None, fast=True)   # <-- no overlay: use PAC bytes
e.call(CAVE | 1, 0, 0, MENU_ID)
e.wid = list(e.wins)[0]

raw = bytes(e.mu.mem_read(FB, 240 * 320 * 2))
hist = {}
map_px = 0
for i in range(240 * 320):
    v = raw[2 * i] | (raw[2 * i + 1] << 8)
    if 40 <= i // 240 < 296:
        map_px += 1
        hist[v] = hist.get(v, 0) + 1
bg = max(hist.values())
print("PAC maps: window=%s colours=%d drawn=%.1f%%"
      % (hex(e.wid), len(hist), 100.0 * (map_px - bg) / map_px))
ok = len(hist) >= 5 and (map_px - bg) > map_px * 0.05
print("RESULT:", "OK" if ok else "FAILED")
sys.exit(0 if ok else 1)
