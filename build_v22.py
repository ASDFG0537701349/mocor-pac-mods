"""
Build v22 on top of v21 (the input PAC is never modified; tfload.pac is not used).

Input : Downloads\\TEST_6_holybooks_plus_epub_v21.pac   (sha256 checked)
Output: Downloads\\TEST_6_holybooks_plus_epub_v22_games.pac

Change vs v21 (UserImg only): the "משחקים" main-menu entry (menu id 0xB0C00, label
0x4000F002, slot 10 since v16) now opens the games collection v22 (games_v22/):
categories, 12 games, real-time timer (MMK win timer), records on D:/E:.
Code caves (all zero in v21, unreferenced by firmware):
  G0 0x88ED8000..0x88EDC000  (old games hub replaced; hooks stay at +0x00/+0x20)
  G1 0x88ED6200..0x88ED8000  (EPUB cave tail; EPUB code ends 0x88ED6148)
  G2 0x88EE2500..0x88EE4000  (PDF cave tail; PDF code ends 0x88EE243D)
Nothing else changes: menu tables, hook heads and every other mod stay byte-identical.
"""
import hashlib, os, shutil, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DL = os.path.join(os.path.expanduser("~"), "Downloads")
BASE = os.path.join(DL, "TEST_6_holybooks_plus_epub_v21.pac")
OUT = os.path.join(DL, "TEST_6_holybooks_plus_epub_v22_games.pac")
BASE_SHA = "13ea0953524975e49988dc52140af4f53e2ea489ffddece6a74e7504103f8910"
SRC = os.path.join(HERE, "games_v22")
BUILD = os.path.join(SRC, "build")

TC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
GCC, OBJCOPY, NM, OBJDUMP = (shutil.which("arm-none-eabi-" + t) or os.path.join(TC, "arm-none-eabi-" + t + ".exe") for t in ("gcc", "objcopy", "nm", "objdump"))
CFLAGS = ["-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-Os", "-Wall", "-Wextra", "-Werror",
          "-ffreestanding", "-fno-builtin", "-nostdlib", "-fno-tree-loop-distribute-patterns",
          "-ffunction-sections", "-fdata-sections", "-fstack-usage",
          "-idirafter", os.path.join(HERE, "zim_reader", "target_include")]
OBJS = ["hub", "g_action", "g_puzzle", "g_soko", "g_chess", "g_board", "mcumax_port"]

USERIMG_OFF, USERIMG_LEN, BASE_VA, CRC_OFF = 966872, 16773120, 0x88000000, 2120
EPUB_VA = 0x88EC0100
CAVES = {".text": (0x88ED8000, 0x88EDC000), ".text1": (0x88ED6200, 0x88ED8000), ".text2": (0x88EE2500, 0x88EE4000)}
OLD_GAMES_END = 0x88ED9754                      # v16 games hub (5972 B) inside G0
MENU_HOOK_PTR, LABEL_HOOK_PTR = 0x88E6811C, 0x88EF40C4
MAIN_ITEMS, MAIN_COUNT, SLOT = 0x88D87BF0, 0x881404AC, 40
MAPS_VA = 0x88EDD000
# words that numerically fall into the caves but sit inside compressed resources
# (no neighbouring pointer, ~140-160 distinct bytes per 256): reviewed 2026-12-03
KNOWN_DATA = {0x887DE748, 0x88A29430, 0x88FC79E0, 0x886C5320, 0x881F3448, 0x88748AF0, 0x8878D39C,
              0x889629A8, 0x889BC2B8,
              0x88F9B36C}  # last: bytes of "ldrb.w r8,[r5,#4]; ldrh r5,[r5,#6]" inside a Thumb function
MOD_RANGES = [(0x88EC0000, 0x88EE8000)]          # our own mods (they chain to the games hooks)


def die(msg):
    sys.exit("ERROR: " + msg)


def crc16(data):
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


def r32(pac, va): return struct.unpack_from("<I", pac, off(va))[0]


def build():
    os.makedirs(BUILD, exist_ok=True)
    subprocess.check_call([sys.executable, "-I", os.path.join(SRC, "gen_assets.py")])
    subprocess.check_call([sys.executable, "-I", os.path.join(SRC, "port_mcumax.py")])
    objs = []
    for n in OBJS:
        o = os.path.join(BUILD, n + ".o")
        subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(SRC, n + ".c"), "-o", o], cwd=BUILD)
        objs.append(o)
    eo = os.path.join(BUILD, "entry.o")
    subprocess.check_call([GCC, "-mcpu=cortex-a7", "-mthumb", "-c", os.path.join(SRC, "entry.S"), "-o", eo])
    elf = os.path.join(BUILD, "games.elf")
    subprocess.check_call([GCC, "-mcpu=cortex-a7", "-mthumb", "-nostdlib", "-nostartfiles", "-T", os.path.join(SRC, "linker.ld"),
                           eo, *objs, "-lgcc", "-Wl,--gc-sections", "-Wl,--undefined=MainMenu_LoadIconsHook", "-Wl,-Map=" + os.path.join(BUILD, "games.map"), "-o", elf])
    syms = {}
    for line in subprocess.check_output([NM, elf], text=True, encoding="utf-8", errors="replace").splitlines():
        p = line.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    hdrs = subprocess.check_output([OBJDUMP, "-h", elf], text=True, encoding="utf-8", errors="replace")
    for sec in hdrs.split("\n"):
        f = sec.split()
        if len(f) > 3 and f[1].startswith(".") and f[1] not in CAVES and int(f[2], 16):
            die(f"unexpected non-empty section {f[1]}")
    blobs = {}
    for sec, (lo, hi) in CAVES.items():
        binf = os.path.join(BUILD, f"games{sec}.bin")
        subprocess.check_call([OBJCOPY, "-O", "binary", "-j", sec, elf, binf])
        blobs[sec] = open(binf, "rb").read()
    # stack: worst frame of every function (call depth is measured in emu2)
    worst = []
    for n in OBJS:
        for line in open(os.path.join(BUILD, n + ".su"), encoding="utf-8"):
            p = line.split("\t")
            worst.append((int(p[1]), p[0].split(":")[-1], p[2].strip()))
    worst.sort(reverse=True)
    if worst[0][0] > 512 or any(k != "static" for _, _, k in worst):
        die(f"unbounded or large stack frame: {worst[:3]}")
    return syms, blobs, worst[:3]


def main():
    raw = open(BASE, "rb").read()
    if hashlib.sha256(raw).hexdigest() != BASE_SHA:
        die("base PAC is not the expected v21 file")
    pac = bytearray(raw)
    log = []
    syms, blobs, worst = build()
    if syms["GamesMenuHook"] != 0x88ED8000 or syms["GamesLabelHook"] != 0x88ED8020:
        die("games hook offsets")

    # ---------------- preconditions (v21 layout) ----------------
    if r32(pac, MENU_HOOK_PTR) != 0x88EDC001 or r32(pac, LABEL_HOOK_PTR) != 0x88EDC021:
        die("hook heads are not the v21 netapps hooks")
    if r32(pac, MAIN_COUNT) != 13 or r32(pac, MAIN_ITEMS + 10 * SLOT) != 0xB0C00 or r32(pac, MAIN_ITEMS + 10 * SLOT + 0x14) != 0x4000F002:
        die("main-menu Games row (slot 10: 0xB0C00 / 0x4000F002) not as in v21")
    maps_code = bytes(pac[off(MAPS_VA):off(0x88EE0000)])
    if struct.pack("<I", 0x88ED8001) not in maps_code or struct.pack("<I", 0x88ED8021) not in maps_code:
        die("maps hooks do not chain to the games hooks")
    if r32(pac, 0x88ED8000 + 0x18) != 0xB0C00 or r32(pac, 0x88ED8000 + 0x1C) != EPUB_VA | 1:
        die("old games hook not where expected")
    for lo, hi in ((OLD_GAMES_END, 0x88EDC000), CAVES[".text1"], CAVES[".text2"]):
        if any(pac[off(lo):off(hi)]):
            die(f"cave {lo:#x}..{hi:#x} not empty")
    if pac[off(0x88ED6147)] == 0 or any(pac[off(0x88ED6148):off(0x88ED6200)]):
        die("EPUB code no longer ends at 0x88ED6148 (gap before G1 not as reviewed)")
    img = bytes(pac[USERIMG_OFF:USERIMG_OFF + USERIMG_LEN])
    for k in range(0, len(img) - 3, 4):
        v = int.from_bytes(img[k:k + 4], "little")
        if any(lo <= v < hi for lo, hi in CAVES.values()):
            va = BASE_VA + k
            if not any(a <= va < b for a, b in MOD_RANGES) and va not in KNOWN_DATA:
                die(f"firmware word at {va:#x} points into a games cave ({v:#x})")

    # ---------------- write the caves ----------------
    for sec, (lo, hi) in CAVES.items():
        code = blobs[sec]
        if len(code) > hi - lo:
            die(f"{sec}: {len(code)} B does not fit {lo:#x}..{hi:#x}")
        pac[off(lo):off(hi)] = bytes(hi - lo)
        pac[off(lo):off(lo) + len(code)] = code
        log.append(f"CODE  {lo:#010x} {len(code):6d} B / {hi - lo} B  games {sec}")
    if r32(pac, 0x88ED8000 + 0x18) != 0xB0C00 or r32(pac, 0x88ED8000 + 0x1C) != EPUB_VA | 1:
        die("new games hook does not chain to EPUB")
    log.append(f"STACK largest frames: {worst}")

    c1, c2 = crc16(pac[:CRC_OFF]), crc16(pac[CRC_OFF + 4:])
    struct.pack_into("<HH", pac, CRC_OFF, c1, c2)
    open(OUT, "wb").write(pac)
    for line in log:
        print(line)
    print(f"wrote {OUT}  CRC1=0x{c1:04x} CRC2=0x{c2:04x}")
    print("sha256", hashlib.sha256(pac).hexdigest())


if __name__ == "__main__":
    main()
