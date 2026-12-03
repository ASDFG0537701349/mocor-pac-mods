"""
Run the maps app inside the strict Unicorn harness with the real israel.map.

  python test_maps.py [--fast] [--zoom N] [--bin maps_z12.bin] [--no-align]

Checks: no crash, no unaligned accesses, heap redzones intact, stack depth,
window creation, text output, key navigation, clean close.
"""
import os, sys, struct, shutil, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault, FB

MAP_Y0, MAP_Y1 = 40, 296     # must match maps_ui.c

PAC = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
SIM = os.path.join(HERE, "simM")
MAP = os.path.expanduser("~/Downloads/israel.map")
CAVE = 0x88EDA000
MENU_ID = 0x000B0D00
emumod.CAVE = CAVE

args = sys.argv[1:]
fast = "--fast" in args
noalign = "--no-align" in args
zoom = 8
binname = "maps.bin"
for i, a in enumerate(args):
    if a == "--zoom":
        zoom = int(args[i + 1])
    if a == "--bin":
        binname = args[i + 1]

if not os.path.isdir(SIM):
    os.makedirs(os.path.join(SIM, "E"))
dst = os.path.join(SIM, "E", "israel.map")
if not os.path.exists(dst):
    try:
        os.link(MAP, dst)
    except OSError:
        shutil.copyfile(MAP, dst)

t0 = time.time()
e = Emu(PAC, SIM, overlay=os.path.join(HERE, binname), fast=fast)
if noalign:
    e.align_check = False
print("harness ready in %.1fs" % (time.time() - t0))

fails = []
def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)))
    if not cond:
        fails.append(name)

try:
    t0 = time.time()
    e.call(CAVE | 1, 0, 0, MENU_ID)
    dt = time.time() - t0
    print("open+paint: %.2fs" % dt)
    check("window created", bool(e.wins), e.wins)
    if e.wins:
        e.wid = list(e.wins)[0]
    texts = [t["text"] for t in e.texts]
    print("texts:", texts)
    check("title drawn", any("מפות" in t for t in texts), texts)
    check("softkeys drawn", any("אפשרויות" in t for t in texts) and any("יציאה" in t for t in texts), texts)
    check("heap blocks", e.allocs >= 1 and e.frees == 0, (e.allocs, e.frees))
    check("heap peak < 200KB", e.peak_heap < 200000, e.peak_heap)
    check("stack < 4KB", e.stack_used() < 4096, e.stack_used())
    code = open(os.path.join(HERE, binname), "rb").read()
    check("rom code unchanged", bytes(e.mu.mem_read(CAVE, len(code))) == code)

    # pixel content: the map area must actually show map data, not just the
    # background fill.  A blank / over-zoomed map used to pass every other
    # check here, so assert on the framebuffer directly.
    raw = bytes(e.mu.mem_read(FB, 240 * 320 * 2))
    hist = {}
    map_px = 0
    for i in range(240 * 320):
        v = raw[2 * i] | (raw[2 * i + 1] << 8)
        y = i // 240
        if MAP_Y0 <= y < MAP_Y1:
            map_px += 1
            hist[v] = hist.get(v, 0) + 1
    bg = max(hist.values()) if hist else 0
    nonbg = map_px - bg
    print("map pixels %d, distinct colours %d, non-background %.1f%%"
          % (map_px, len(hist), 100.0 * nonbg / max(map_px, 1)))
    check("map has >=5 colours", len(hist) >= 5, len(hist))
    check("map not blank (>5% drawn)", nonbg > map_px * 0.05, nonbg / max(map_px, 1))

    # pan + zoom
    for k, label in ((0x09, "up(2)"), (0x0F, "down(8)"), (0x0B, "left(4)"), (0x0D, "right(6)"),
                     (0x11, "star-zoom-in"), (0x12, "hash-zoom-out")):
        e.texts = []
        t0 = time.time()
        e.key(k)
        print("key %-14s %.2fs  texts=%s" % (label, time.time() - t0,
                                             [t["text"] for t in e.texts][:4]))
    check("survived navigation", True)

    # full repaint
    e.texts = []
    t0 = time.time()
    e.msg(0xF024)
    print("repaint: %.2fs" % (time.time() - t0))
    check("repaint texts", len(e.texts) > 0, len(e.texts))

    # close
    e.key(0x17)     # RSK
    check("closed cleanly", e.wid not in e.wins, e.wins)
    check("ctx freed", e.frees == 1 and e.cur_heap == 0, (e.frees, e.cur_heap))
    check("no violations", not e.violations, e.violations[:5])
except Fault as ex:
    check("no fault", False, ex)

print("\nRESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
