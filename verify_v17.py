"""Verify the v17 PAC: CRCs, menu layout, hooks, and that every menu entry opens."""
import os, sys, struct

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "firmware_notes_epub_v2", "emu2"))
from emu import Emu, Fault

PAC = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v17_maps_tools.pac"
B = 966872
fails = []
def check(n, c, d=""):
    print(("PASS " if c else "FAIL ") + n + ("" if c else "  :: " + str(d)))
    if not c: fails.append(n)

def crc16(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF

d = open(PAC, "rb").read()
def off(va): return B + (va - 0x88000000)
c1, c2 = struct.unpack_from("<HH", d, 2120)
check("CRC1", c1 == crc16(d[:2120]), hex(c1))
check("CRC2", c2 == crc16(d[2124:]), hex(c2))
check("menu count 13", struct.unpack_from("<I", d, off(0x88140490))[0] == 13)
for idx, mid, lab in ((10, 0x000B0C00, 0x4000F002), (11, 0x000B0D00, 0x4000F003),
                      (12, 0x000B0F00, 0x4000F005)):
    mid2, lab2 = struct.unpack_from("<I", d, off(0x88D87BF0 + idx * 40))[0], \
                 struct.unpack_from("<I", d, off(0x88D87BF0 + idx * 40 + 20))[0]
    check(f"slot {idx}", (mid2, lab2) == (mid, lab), (hex(mid2), hex(lab2)))
check("menu hook -> tools", struct.unpack_from("<I", d, off(0x88E6811C))[0] == 0x88EDD001)
check("label hook -> tools", struct.unpack_from("<I", d, off(0x88EF40C4))[0] == 0x88EDD021)

SIM = os.path.join(HERE, "firmware_notes_epub_v2", "emu2", "simT")

def run(menu_id, expect_win, keys=()):
    e = Emu(PAC, SIM, fast=True)
    e.add_stub(0x88B2EAE6, lambda: e.ret(1))
    hook = struct.unpack_from("<I", d, off(0x88E6811C))[0]
    e.call(hook, 0, 0, menu_id)
    if not e.wins:
        check(f"menu {menu_id:#x} created a window", False, "no window")
        return e
    e.wid = list(e.wins)[0]
    for k in keys:
        e.key(k)
    ok = expect_win in e.wins
    check(f"menu {menu_id:#x} -> {expect_win:#x}", ok, list(e.wins))
    return e

run(0x000B0C00, 0x00330078)      # games
run(0x000B0D00, 0x00330079)      # maps (decodes a real tile)
run(0x000B0F00, 0x0033007B)      # tools
run(0x000B0F00, 0x00330077, keys=(0x0C,))   # tools -> EPUB
run(0x000B0F00, 0x0033007A, keys=(0x0F, 0x0C))  # tools -> browser

print("RESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
