"""Probe which firmware menu ids open which windows."""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "firmware_notes_epub_v2", "emu2"))
from emu import Emu

PAC = os.path.join(os.path.expanduser("~"), "Downloads",
                   "TEST_6_holybooks_plus_epub_v17_maps_tools.pac")
SIM = os.path.join(HERE, "firmware_notes_epub_v2", "emu2", "simT")

IDS = [0x000B0004, 0x000B0002, 0x000B0100, 0x000B0200, 0x000B0400,
       0x000B0402, 0x000B0900, 0x000B0A00]

for mid in IDS:
    e = Emu(PAC, SIM, fast=True)
    e.add_stub(0x88B2EAE6, lambda: e.ret(1))
    try:
        e.call(0x88EDD001, 0, 0, mid)
        print(hex(mid), "wins", [hex(w) for w in e.wins], "texts", e.texts[:6])
    except Exception as ex:
        print(hex(mid), "EXC", type(ex).__name__, ex)
