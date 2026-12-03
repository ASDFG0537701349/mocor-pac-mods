"""Emulator smoke test for the "כלים" launcher window."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault

PAC = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
SIM = os.path.join(HERE, "simT")
CAVE = 0x88EDD000
emumod.CAVE = CAVE
fails = []

def check(n, c, d=""):
    print(("PASS " if c else "FAIL ") + n + ("" if c else "  :: " + str(d)))
    if not c: fails.append(n)

def new():
    e = Emu(PAC, SIM, overlay=os.path.join(HERE, "tools.bin"), fast=True)
    e.add_stub(0x88B2EAE6, lambda: e.ret(1))   # GPRS status query used by browser
    e.call(CAVE | 1, 0, 0, 0x000B0F00)
    e.wid = list(e.wins)[0]
    return e

try:
    e = new()
    texts = [t["text"] for t in e.texts]
    print("texts:", texts)
    check("window created", e.wid == 0x0033007B, hex(e.wid))
    check("title כלים", any("כלים" in t for t in texts), texts)
    check("two rows", any("קורא" in t for t in texts) and any("דפדפן" in t for t in texts), texts)
    check("softkeys", any("פתח" in t for t in texts) and any("חזור" in t for t in texts), texts)

    e.texts = []
    e.key(0x0F)   # down
    check("repaint after nav", len(e.texts) > 0, len(e.texts))

    e.texts = []
    e.key(0x0C)   # OK -> browser
    print("windows:", [hex(x) for x in e.wins])
    check("browser opened", 0x0033007A in e.wins, list(e.wins))
    check("tools closed", 0x0033007B not in e.wins, list(e.wins))
    check("no violations", not e.violations, e.violations[:5])

    e2 = new()
    e2.key(0x0C)  # OK -> EPUB (sel 0)
    print("windows:", [hex(x) for x in e2.wins])
    check("epub opened", 0x00330077 in e2.wins, list(e2.wins))
    check("tools closed (epub)", 0x0033007B not in e2.wins, list(e2.wins))
except Fault as ex:
    check("no fault", False, ex)

print("RESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
