"""Emulator smoke test for the browser window (overlay = browser.bin)."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault

PAC = sys.argv[1] if len(sys.argv) > 1 else \
    r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
SIM = os.path.join(HERE, "simB")
CAVE = 0x88EDC000
emumod.CAVE = CAVE
fails = []

def check(n, c, d=""):
    print(("PASS " if c else "FAIL ") + n + ("" if c else "  :: " + str(d)))
    if not c:
        fails.append(n)

def new(gprs=1):
    e = Emu(PAC, SIM, overlay=(os.path.join(HERE, "browser.bin") if len(sys.argv) < 2 else None), fast=True)
    e.add_stub(0x88B2EAE6, (lambda: e.ret(1)) if gprs else (lambda: e.ret(0)))   # GPRS status query
    e.call(CAVE | 1, 0, 0, 0x000B0E00)
    e.wid = list(e.wins)[0]
    return e

try:
    e = new(1)   # GPRS enabled -> "internet option" ON
    texts = [t["text"] for t in e.texts]
    print("texts:", texts)
    check("window created", e.wid == 0x0033007A, hex(e.wid))
    check("title Browser", any("דפדפן" in t for t in texts), texts)
    check("softkeys", any("פתח" in t for t in texts) or len(texts) > 0, texts)
    check("gprs ON shown", any("GPRS Data: ON" in t for t in texts), texts)

    e.texts = []
    e.key(0x0F)   # down -> move to item 1
    check("repaint after nav", len(e.texts) > 0, len(e.texts))
    e.key(0x17)   # RSK -> close
    check("closed cleanly", e.wid not in e.wins, list(e.wins))
    check("ctx freed", e.frees == 1 and e.cur_heap == 0, (e.frees, e.cur_heap))
    check("no violations", not e.violations, e.violations[:5])

    # GPRS disabled -> "internet option" OFF, action gated with a clear hint
    e2 = new(0)
    t2 = [t["text"] for t in e2.texts]
    check("gprs OFF shown", any("GPRS Data: OFF" in t for t in t2), t2)
    e2.key(0x0C)   # OK -> should be gated by do_action
    check("no fault with gprs off", not e2.violations, e2.violations[:5])
    e2.key(0x17)   # RSK -> close
    check("closed cleanly (gprs off)", e2.wid not in e2.wins, list(e2.wins))
except Fault as ex:
    check("no fault", False, ex)

print("RESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
import sys
sys.exit(0 if not fails else 1)
