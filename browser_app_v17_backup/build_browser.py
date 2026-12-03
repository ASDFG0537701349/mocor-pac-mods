"""
Build browser.c and patch it into a Spreadtrum PAC firmware.

Usage:
    python build_browser.py <input.pac> <output.pac>
"""
import os
import struct
import subprocess
import sys

TOOLCHAIN = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
GCC     = os.path.join(TOOLCHAIN, "arm-none-eabi-gcc.exe")
OBJCOPY = os.path.join(TOOLCHAIN, "arm-none-eabi-objcopy.exe")
SIZE    = os.path.join(TOOLCHAIN, "arm-none-eabi-size.exe")
NM      = os.path.join(TOOLCHAIN, "arm-none-eabi-nm.exe")

BASE_VA     = 0x88000000
USERIMG_OFF = 966872
CAVE_VA     = 0x88EDC000
CAVE_SIZE   = 0x8000

GROUP_SLOTS_VA  = 0x88D87BF0
SLOT_SIZE       = 40
NEW_SLOT_INDEX  = 13
GROUP_COUNT_VA  = 0x881404AC

MENU_HOOK_PTR_VA  = 0x88E6811C
LABEL_HOOK_PTR_VA = 0x88EF40C4
PREV_MENU_HOOK    = 0x88EDA001
PREV_LABEL_HOOK   = 0x88EDA021

BROWSER_MENU_ID  = 0x000B0E00
BROWSER_LABEL_ID = 0x4000F004

CRC_OFF = 2120


def die(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    sys.exit(1)


def va_to_pac(va):
    return USERIMG_OFF + (va - BASE_VA)


def _make_crc_table():
    table = []
    for i in range(256):
        crc = i
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
        table.append(crc)
    return table


_CRC_TABLE = _make_crc_table()


def crc16_sprd(data):
    crc = 0
    tbl = _CRC_TABLE
    for b in data:
        crc = (crc >> 8) ^ tbl[(crc ^ b) & 0xFF]
    return crc & 0xFFFF


def read_u32(buf, va):
    return struct.unpack_from("<I", buf, va_to_pac(va))[0]


def write_u32(buf, va, value):
    struct.pack_into("<I", buf, va_to_pac(va), value)


def check_range(buf, va, length, what):
    off = va_to_pac(va)
    if off < 0 or off + length > len(buf):
        die(f"{what} (VA 0x{va:08X}, {length} bytes) is outside the PAC file")


def get_symbols(elf):
    out = subprocess.check_output([NM, elf], text=True)
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


def build(here):
    elf  = os.path.join(here, "browser.elf")
    binf = os.path.join(here, "browser.bin")

    cmd = [
        GCC, "-mcpu=cortex-a7", "-mthumb", "-Os",
        "-Wall", "-Wextra", "-Werror",
        "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
        "-fno-tree-loop-distribute-patterns",
        "-ffunction-sections", "-fdata-sections",
        "-Wl,--gc-sections",
        "-T", os.path.join(here, "linker.ld"),
        os.path.join(here, "entry.S"),
        os.path.join(here, "browser.c"),
        "-lgcc", "-o", elf,
    ]
    subprocess.check_call(cmd)
    subprocess.check_call([OBJCOPY, "-O", "binary", "-j", ".text", elf, binf])
    print(subprocess.check_output([SIZE, elf], text=True).strip())

    syms = get_symbols(elf)
    expect = {
        "BrowserMenuHook":  CAVE_VA + 0x00,
        "BrowserLabelHook": CAVE_VA + 0x20,
    }
    for name, addr in expect.items():
        got = syms.get(name)
        if got is None or (got & ~1) != addr:
            die(f"{name} is at {got and hex(got)}, expected 0x{addr:08X}")

    with open(binf, "rb") as f:
        code = f.read()
    if len(code) > CAVE_SIZE:
        die(f"binary is {len(code)} bytes, cave is only {CAVE_SIZE}")
    print(f"Binary size: {len(code)} bytes ({len(code) * 100 // CAVE_SIZE}% of cave)")
    return code


def patch(pac, code):
    check_range(pac, CAVE_VA, len(code), "code cave")
    off_cave = va_to_pac(CAVE_VA)
    if any(pac[off_cave : off_cave + len(code)]):
        die(f"target cave 0x{CAVE_VA:08X} is not empty (already patched?)")
    pac[off_cave : off_cave + len(code)] = code

    for ptr_va, prev, new, name in (
        (MENU_HOOK_PTR_VA,  PREV_MENU_HOOK,  CAVE_VA + 0x01, "menu hook"),
        (LABEL_HOOK_PTR_VA, PREV_LABEL_HOOK, CAVE_VA + 0x21, "label hook"),
    ):
        check_range(pac, ptr_va, 4, name)
        cur = read_u32(pac, ptr_va)
        if cur != prev:
            die(f"{name} pointer at 0x{ptr_va:08X} is 0x{cur:08X}, expected 0x{prev:08X}")
        write_u32(pac, ptr_va, new)

    check_range(pac, GROUP_COUNT_VA, 4, "group count")
    count = read_u32(pac, GROUP_COUNT_VA)
    if count != NEW_SLOT_INDEX:
        die(f"group A has {count} items, expected {NEW_SLOT_INDEX}")

    slot0_va  = GROUP_SLOTS_VA
    slotN_va  = GROUP_SLOTS_VA + NEW_SLOT_INDEX * SLOT_SIZE
    check_range(pac, slotN_va, SLOT_SIZE, "menu slot")
    slot0  = va_to_pac(slot0_va)
    slotN  = va_to_pac(slotN_va)
    if any(pac[slotN : slotN + SLOT_SIZE]):
        print(f"WARNING: slot [{NEW_SLOT_INDEX}] at 0x{slotN_va:08X} was not empty - overwriting")

    pac[slotN : slotN + SLOT_SIZE] = pac[slot0 : slot0 + SLOT_SIZE]
    struct.pack_into("<I", pac, slotN + 0x00, BROWSER_MENU_ID)
    struct.pack_into("<I", pac, slotN + 0x04, 0)
    struct.pack_into("<I", pac, slotN + 0x14, BROWSER_LABEL_ID)
    write_u32(pac, GROUP_COUNT_VA, NEW_SLOT_INDEX + 1)

    c1 = crc16_sprd(pac[:CRC_OFF])
    c2 = crc16_sprd(pac[CRC_OFF + 4:])
    struct.pack_into("<HH", pac, CRC_OFF, c1, c2)
    return c1, c2


def main():
    if len(sys.argv) != 3:
        die("usage: python build_browser.py <input.pac> <output.pac>")
    in_pac, out_pac = sys.argv[1], sys.argv[2]
    if not os.path.isfile(in_pac):
        die(f"input PAC not found: {in_pac}")
    if os.path.abspath(in_pac) == os.path.abspath(out_pac):
        die("output must be a different file than input")

    here = os.path.dirname(os.path.abspath(__file__))
    code = build(here)

    with open(in_pac, "rb") as f:
        pac = bytearray(f.read())

    c1, c2 = patch(pac, code)

    with open(out_pac, "wb") as f:
        f.write(pac)
    print(f"Wrote {out_pac} (CRC1=0x{c1:04x}, CRC2=0x{c2:04x})")


if __name__ == "__main__":
    main()
