"""
Build v17: real Israel maps + "כלים" tools category.

Inputs : v16 PAC (base), israel_maps/maps.bin, tools_app/tools.bin
Output : v17 PAC in ~/Downloads

Changes vs v16:
  * 0x88EDA000  maps app replaced with the real ILMP vector renderer
  * 0x88EDD000  new "כלים" launcher window (EPUB + browser)
  * main menu    slot10 = Games, slot11 = Maps, slot12 = Tools, count = 13
  * menu hook   0x88E6811C -> Tools (chains Browser -> Maps -> Games -> FW)
  * label hook  0x88EF40C4 -> Tools (chains Browser -> Maps -> Games -> FW)
"""
import os, struct, sys

BASE = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
OUT  = r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v17_maps_tools.pac"

BASE_VA = 0x88000000
USERIMG_OFF = 966872
MAPS_VA  = 0x88EDA000
MAPS_MAX = 0x2000          # until the browser cave at 0x88EDC000
TOOLS_VA = 0x88EDD000
TOOLS_MAX = 0x3000

MENU_BASE = 0x88D87BF0     # 40-byte slots
MENU_COUNT_PTR = 0x88140490
MENU_HOOK_PTR  = 0x88E6811C
LABEL_HOOK_PTR = 0x88EF40C4

SLOT_GAMES = (0x000B0C00, 0, 0x40000011, 0x40000001, 0x40000012, 0x4000F002, 0, 0, 0, 0)
SLOT_MAPS  = (0x000B0D00, 0, 0x40000011, 0x40000001, 0x40000012, 0x4000F003, 0, 0, 0, 0)
SLOT_TOOLS = (0x000B0F00, 0, 0x40000011, 0x40000001, 0x40000012, 0x4000F005, 0, 0, 0, 0)


def crc16_sprd(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF


def va_to_pac(va):
    return USERIMG_OFF + (va - BASE_VA)


def put(pac, va, data):
    o = va_to_pac(va)
    pac[o:o + len(data)] = data


def get32(pac, va):
    o = va_to_pac(va)
    return struct.unpack_from("<I", pac, o)[0]


def put32(pac, va, v):
    struct.pack_into("<I", pac, va_to_pac(va), v & 0xFFFFFFFF)


here = os.path.dirname(os.path.abspath(__file__))
maps = open(os.path.join(here, "israel_maps", "maps.bin"), "rb").read()
tools = open(os.path.join(here, "tools_app", "tools.bin"), "rb").read()

if len(maps) > MAPS_MAX:
    sys.exit(f"maps.bin is {len(maps)} bytes, cave only holds {MAPS_MAX}")
if len(tools) > TOOLS_MAX:
    sys.exit(f"tools.bin is {len(tools)} bytes, cave only holds {TOOLS_MAX}")

pac = bytearray(open(BASE, "rb").read())

# caves (clear first so stale bytes from the old app never remain)
put(pac, MAPS_VA, bytes(MAPS_MAX))
put(pac, MAPS_VA, maps)
put(pac, TOOLS_VA, bytes(TOOLS_MAX))
put(pac, TOOLS_VA, tools)

# main menu: Games, Maps, Tools
for idx, slot in ((10, SLOT_GAMES), (11, SLOT_MAPS), (12, SLOT_TOOLS)):
    struct.pack_into("<10I", pac, va_to_pac(MENU_BASE + idx * 40), *slot)
put32(pac, MENU_COUNT_PTR, 13)

# hook chain heads
put32(pac, MENU_HOOK_PTR, TOOLS_VA | 1)
put32(pac, LABEL_HOOK_PTR, TOOLS_VA | 0x21)

c1 = crc16_sprd(pac[:2120])
c2 = crc16_sprd(pac[2124:])
struct.pack_into("<HH", pac, 2120, c1, c2)
open(OUT, "wb").write(pac)

print(f"maps   {len(maps):6d} B @ {MAPS_VA:#010x} (max {MAPS_MAX})")
print(f"tools  {len(tools):6d} B @ {TOOLS_VA:#010x} (max {TOOLS_MAX})")
print(f"menu   count=13 slots: 10=Games 11=Maps 12=Tools")
print(f"hooks  menu -> {TOOLS_VA | 1:#010x}   label -> {TOOLS_VA | 0x21:#010x}")
print(f"wrote  {OUT}  (CRC1=0x{c1:04x}, CRC2=0x{c2:04x})")
