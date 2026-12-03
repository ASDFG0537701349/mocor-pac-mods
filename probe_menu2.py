"""Probe firmware menu ids with the kernel image mapped too."""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "firmware_notes_epub_v2", "emu2"))
from emu import Emu

PAC = os.path.join(os.path.expanduser("~"), "Downloads",
                   "TEST_6_holybooks_plus_epub_v17_maps_tools.pac")
SIM = os.path.join(HERE, "firmware_notes_epub_v2", "emu2", "simT")

KERN_OFF = 39031240
KERN_VA = 0x80A05E00
raw = open(PAC, "rb").read()

IDS = [int(x, 16) for x in sys.argv[1:]] or [0x000B0200, 0x000B0100]

for mid in IDS:
    e = Emu(PAC, SIM, fast=True)
    e.add_stub(0x88B2EAE6, lambda: e.ret(1))
    # map kernel image
    for base, size in ((0x80A00000, 0x600000), (0x81100000, 0xF00000)):
        e.mu.mem_map(base, size)
        o = KERN_OFF + (base - KERN_VA)
        e.mu.mem_write(base, raw[o:o + size])
    try:
        e.call(0x88EDD001, 0, 0, mid)
        print(hex(mid), "wins", [hex(w) for w in e.wins], "texts", e.texts[:8])
    except Exception as ex:
        print(hex(mid), "EXC", type(ex).__name__, ex)
