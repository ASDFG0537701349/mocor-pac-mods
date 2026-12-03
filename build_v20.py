"""
Build v20: native Dorado browser + "Mobile data" switch in Settings, on top of v17.

Input : Downloads\\TEST_6_holybooks_plus_epub_v17_maps_tools.pac   (sha256 checked)
Output: Downloads\\TEST_6_holybooks_plus_epub_v20_browser_data.pac

Changes vs v17 (all inside UserImg; no other partition is touched):
  * 0x88EDC000  stub browser (browser.bin) replaced by netapps.bin:
                  menu 0xB0F60 -> native Dorado browser Entry (0x88678D0B)
                  menu 0xB0F20 -> toggle MMIAPICONNECTION_SetGPRSSwitchStatus
                  label 0x4000F004 "דפדפן", label 0x4000F006 live data state
  * 0x88EDD000  Tools rebuilt: own id 0xB0F00 -> 0xB0F80 (0xB0F00 is Settings > About),
                browser row launches 0xB0F60 (0xB0E00 is Vaada's network-search item)
  * main menu   slot 12 id 0xB0F00 -> 0xB0F80, slot 13 id 0xB0E00 -> 0xB0F60
  * Settings    group 0x88140478: count 13 -> 12 (v17 had set 13 by mistake: 2 blank rows);
                new item "Mobile data" inserted right after "Connections" (רשת)
Hook chain is unchanged: dispatcher -> ... -> Tools 0x88EDD001 -> netapps 0x88EDC001 -> Maps -> ...
"""
import hashlib, os, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DL = os.path.join(os.path.expanduser("~"), "Downloads")
BASE = os.path.join(DL, "TEST_6_holybooks_plus_epub_v17_maps_tools.pac")
OUT = os.path.join(DL, "TEST_6_holybooks_plus_epub_v20_browser_data.pac")
BASE_SHA = "3d57287ef4edb8049a5f9d537b18f44df1bf2b1f8270704789673b100223beef"

TC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
GCC = os.path.join(TC, "arm-none-eabi-gcc.exe")
OBJCOPY = os.path.join(TC, "arm-none-eabi-objcopy.exe")
NM = os.path.join(TC, "arm-none-eabi-nm.exe")

USERIMG_OFF = 966872
USERIMG_LEN = 16773120
BASE_VA = 0x88000000
CRC_OFF = 2120

NET_VA, NET_MAX = 0x88EDC000, 0x1000
TOOLS_VA, TOOLS_MAX = 0x88EDD000, 0x3000

MENU_HOOK_PTR, LABEL_HOOK_PTR = 0x88E6811C, 0x88EF40C4

MAIN_ITEMS = 0x88D87BF0           # group B (main menu), 40-byte items
SET_DESC = 0x88140478             # group A (Settings) descriptor, count at +0x18
SET_ITEMS = 0x88F0C700
SLOT = 40

ID_TOOLS_OLD, ID_TOOLS = 0x000B0F00, 0x000B0F80
ID_BROWSER_OLD, ID_BROWSER = 0x000B0E00, 0x000B0F60
ID_DATA, LABEL_DATA = 0x000B0F20, 0x4000F006
SETTINGS_IDS = [0x1B, 0x1A, 0x6B, 0x1D, 0x1E, 0x20, 0x21, 0xB0500, 0xC0043, 0xB0880, 0xB0F00]
CONNECTIONS_ID = 0x1E

CFLAGS = ["-mcpu=cortex-a7", "-mthumb", "-Os", "-Wall", "-Wextra", "-Werror",
          "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
          "-fno-tree-loop-distribute-patterns"]


def die(msg):
    sys.exit("ERROR: " + msg)


def crc16_sprd(data):
    tbl = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
        tbl.append(c)
    crc = 0
    for b in data:
        crc = (crc >> 8) ^ tbl[(crc ^ b) & 0xFF]
    return crc


def off(va):
    o = USERIMG_OFF + (va - BASE_VA)
    if not USERIMG_OFF <= o < USERIMG_OFF + USERIMG_LEN:
        die(f"VA {va:#x} outside UserImg")
    return o


def r32(pac, va):
    return struct.unpack_from("<I", pac, off(va))[0]


def w32(pac, va, v):
    struct.pack_into("<I", pac, off(va), v)


def build(d, srcs, name, expect):
    elf, binf = os.path.join(d, name + ".elf"), os.path.join(d, name + ".bin")
    subprocess.check_call([GCC, *CFLAGS, "-T", os.path.join(d, "linker.ld"),
                           *[os.path.join(d, s) for s in srcs], "-lgcc", "-o", elf])
    subprocess.check_call([OBJCOPY, "-O", "binary", "-j", ".text", elf, binf])
    syms = {}
    for line in subprocess.check_output([NM, elf], text=True).splitlines():
        p = line.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    for s, a in expect.items():
        if (syms.get(s, 0) & ~1) != a:
            die(f"{name}: {s} at {syms.get(s)!r}, expected {a:#x}")
    return open(binf, "rb").read(), syms


def put_code(pac, va, maxlen, code, name):
    if len(code) > maxlen:
        die(f"{name} is {len(code)} B, cave holds {maxlen}")
    o = off(va)
    pac[o:o + maxlen] = bytes(maxlen)
    pac[o:o + len(code)] = code


def main():
    raw = open(BASE, "rb").read()
    if hashlib.sha256(raw).hexdigest() != BASE_SHA:
        die("base PAC is not the expected v17 file")
    pac = bytearray(raw)

    net, nsyms = build(os.path.join(HERE, "netapps_app"), ["entry.S", "netapps.c"], "netapps",
                       {"NetMenuHook": NET_VA, "NetLabelHook": NET_VA + 0x20})
    tools, _ = build(os.path.join(HERE, "tools_app"), ["entry.S", "tools_ui.c"], "tools",
                     {"Tools_Entry": TOOLS_VA, "ToolsLabelHook": TOOLS_VA + 0x20})

    # --- preconditions: the v17 layout we expect to patch ---
    if r32(pac, MENU_HOOK_PTR) != TOOLS_VA | 1 or r32(pac, LABEL_HOOK_PTR) != TOOLS_VA | 0x21:
        die("hook chain head is not Tools")
    if r32(pac, MAIN_ITEMS + 12 * SLOT) != ID_TOOLS_OLD or r32(pac, MAIN_ITEMS + 13 * SLOT) != ID_BROWSER_OLD:
        die("main-menu slots 12/13 are not Tools/Browser")
    if r32(pac, SET_DESC) != SET_ITEMS or r32(pac, SET_DESC + 0x18) != 13:
        die("settings group descriptor not as in v17")
    items = [bytes(pac[off(SET_ITEMS + i * SLOT):off(SET_ITEMS + (i + 1) * SLOT)]) for i in range(15)]
    if [struct.unpack_from("<I", it)[0] for it in items[:11]] != SETTINGS_IDS or any(b"".join(items[11:])):
        die("settings items not as in v17")

    # --- code caves ---
    put_code(pac, NET_VA, NET_MAX, net, "netapps.bin")
    put_code(pac, TOOLS_VA, TOOLS_MAX, tools, "tools.bin")

    # --- main menu ids ---
    w32(pac, MAIN_ITEMS + 12 * SLOT, ID_TOOLS)
    w32(pac, MAIN_ITEMS + 13 * SLOT, ID_BROWSER)

    # --- settings: insert "Mobile data" after Connections, same softkeys as Connections ---
    conn = items[SETTINGS_IDS.index(CONNECTIONS_ID)]
    data_item = bytearray(conn)
    struct.pack_into("<I", data_item, 0x00, ID_DATA)
    struct.pack_into("<I", data_item, 0x14, LABEL_DATA)
    k = SETTINGS_IDS.index(CONNECTIONS_ID) + 1
    new_items = items[:k] + [bytes(data_item)] + items[k:11]
    blob = b"".join(new_items)
    o = off(SET_ITEMS)
    pac[o:o + 15 * SLOT] = blob + bytes(15 * SLOT - len(blob))
    w32(pac, SET_DESC + 0x18, len(new_items))

    c1 = crc16_sprd(pac[:CRC_OFF])
    c2 = crc16_sprd(pac[CRC_OFF + 4:])
    struct.pack_into("<HH", pac, CRC_OFF, c1, c2)
    open(OUT, "wb").write(pac)

    print(f"netapps {len(net):5d} B @ {NET_VA:#x} (max {NET_MAX})")
    print(f"tools   {len(tools):5d} B @ {TOOLS_VA:#x} (max {TOOLS_MAX})")
    print(f"settings items: {len(new_items)} (Mobile data at index {k})")
    print(f"wrote {OUT}  CRC1=0x{c1:04x} CRC2=0x{c2:04x}")
    print("sha256", hashlib.sha256(pac).hexdigest())


if __name__ == "__main__":
    main()
