"""Emulator smoke test for the games hub window."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault

PAC = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
SIM = os.path.join(HERE, "simG")
CAVE = 0x88ED8000
emumod.CAVE = CAVE
fails = []

def check(n, c, d=""):
    print(("PASS " if c else "FAIL ") + n + ("" if c else "  :: " + str(d)))
    if not c:
        fails.append(n)

try:
    e = Emu(PAC, SIM, overlay=os.path.join(HERE, "games_hub.bin"), fast=True)
    e.add_stub(0x88B2EAE6, lambda: e.ret(1))
    e.call(CAVE | 1, 0, 0, 0x000B0C00)
    e.wid = list(e.wins)[0]
    texts = [t["text"] for t in e.texts]
    print("texts:", texts)
    check("window created", e.wid == 0x00330078, hex(e.wid))
    check("title משחקים", any("משחקים" in t for t in texts), texts)
    check("heap", e.allocs >= 1 and e.frees == 0, (e.allocs, e.frees))

    e.texts = []
    e.key(0x0F)   # down
    check("repaint after nav", len(e.texts) > 0, len(e.texts))
    e.key(0x17)   # RSK -> close
    check("closed cleanly", e.wid not in e.wins, list(e.wins))
    check("ctx freed", e.frees == 1 and e.cur_heap == 0, (e.frees, e.cur_heap))
    check("no violations", not e.violations, e.violations[:5])
except Fault as ex:
    check("no fault", False, ex)

print("RESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
import sys
sys.exit(0 if not fails else 1)
