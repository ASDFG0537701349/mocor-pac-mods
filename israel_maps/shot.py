"""Render the maps app in the emulator and save the framebuffer as PNG."""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, FB
from PIL import Image

CAVE = 0x88EDA000
emumod.CAVE = CAVE

PAC = os.path.join(os.path.expanduser("~"), "Downloads",
                   "TEST_6_holybooks_plus_epub_v17_maps_tools.pac")
SIM = os.path.join(HERE, "simM")
BIN = os.path.join(HERE, "maps_z12.bin")

zoom = int(sys.argv[1]) if len(sys.argv) > 1 else 12
binname = sys.argv[2] if len(sys.argv) > 2 else BIN
keys = [int(x, 16) for x in sys.argv[3:]]

e = Emu(PAC, SIM, overlay=binname, fast=True)
e.call(CAVE | 1, 0, 0, 0x000B0D00)      # overlay is loaded at the EPUB cave
e.wid = list(e.wins)[0]
for k in keys:
    e.key(k)

raw = bytes(e.mu.mem_read(FB, 240 * 320 * 2))
print("texts", e.texts[:8])
img = Image.new("RGB", (240, 320))
px = img.load()
for y in range(320):
    for x in range(240):
        v = raw[(y * 240 + x) * 2] | (raw[(y * 240 + x) * 2 + 1] << 8)
        r = (v >> 11) & 0x1F
        g = (v >> 5) & 0x3F
        b = v & 0x1F
        px[x, y] = (r * 255 // 31, g * 255 // 63, b * 255 // 31)

out = os.path.join(HERE, "shot_%d.png" % zoom)
img.resize((480, 640), Image.NEAREST).save(out)
print("saved", out, "unique colours", len(set(raw[i] for i in range(0, len(raw), 2))))
