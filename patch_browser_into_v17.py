"""Patch the NEW browser code into a copy of the v17 PAC and recompute CRCs.

Keeps the hook chain / menu layout of v17 intact (menu hook -> tools launcher).
"""
import os, struct, sys

USERIMG_OFF = 966872
BASE_VA = 0x88000000
CAVE_VA = 0x88EDC000
CRC_OFF = 2120

def crc16_sprd(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF

def va_to_pac(va):
    return USERIMG_OFF + (va - BASE_VA)

src = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v17_maps_tools.pac"
out = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v17_maps_tools.pac"
binf = r"C:\Users\משתמש\Desktop\PAC\browser_app\browser.bin"

pac = bytearray(open(src, "rb").read())
code = open(binf, "rb").read()
off = va_to_pac(CAVE_VA)
print("cave pac offset", hex(off), "len", len(code))
assert off + len(code) <= len(pac)
pac[off:off + len(code)] = code
c1 = crc16_sprd(pac[:CRC_OFF])
c2 = crc16_sprd(pac[CRC_OFF + 4:])
struct.pack_into("<HH", pac, CRC_OFF, c1, c2)
open(out, "wb").write(pac)
print("wrote", out, "CRC1=0x%04x CRC2=0x%04x" % (c1, c2))
