"""
Build v21 on top of v20 (the input PAC is never modified; tfload.pac is not used).

Input : Downloads\\TEST_6_holybooks_plus_epub_v20_browser_data.pac   (sha256 checked)
Output: Downloads\\TEST_6_holybooks_plus_epub_v21.pac

Changes vs v20 (UserImg only):
  * "כלים" group: the "Tools" row (0xB0F80) and the "Browser" row (0xB0F60) are
    removed; EPUB/PDF reader gets its own row back (0xB0B00, label 0x4000F001,
    as in v16).  Count 14 -> 13, no empty row.  Tools app code removed.
  * hook-chain heads -> netapps (0x88EDC001 / 0x88EDC021); chain:
    netapps -> maps (0x88EDD000) -> games (0x88ED8000) -> EPUB (0x88EC0100) -> stock
  * netapps v21 @0x88EDC000:
      - browser only via dialer code #0537701349# (b.w at 0x88AF3972), respects the
        mobile-data switch (alert 0x4000F007 when OFF)
      - Dorado Entry gated (b.w at 0x88678D0A): every other entry point is refused
      - free-text search in the address bar (bl at 0x88B75B5E -> SearchWrap)
      - BT A2DP sniff check (bl at 0x8801694E), ported from v18 fixes_patch
  * BT data patches from v18/v19 fixes_patch (A2DP 8 s timeout, SBC packet free,
    exit-sniff, HCI_ALLOC accounting)
  * Israel maps moved 0x88EDA000 -> 0x88EDD000, with map-file chooser (card)
  * EPUB reader rebuilt with PDF support; PDF engine in its own cave 0x88EE0000
"""
import hashlib, os, shutil, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DL = os.path.join(os.path.expanduser("~"), "Downloads")
BASE = os.path.join(DL, "TEST_6_holybooks_plus_epub_v20_browser_data.pac")
OUT = os.path.join(DL, "TEST_6_holybooks_plus_epub_v21.pac")
BASE_SHA = "9f652b70bfb382655e67a6399fa68b1221a5d133ee5d835cb869b02913745cca"
BUILD = os.path.join(HERE, "build_v21")

TC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
GCC, OBJCOPY, NM = (shutil.which("arm-none-eabi-" + t) or os.path.join(TC, "arm-none-eabi-" + t + ".exe") for t in ("gcc", "objcopy", "nm"))
CFLAGS = ["-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-Os", "-Wall", "-Wextra", "-Werror",
          "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles", "-fno-tree-loop-distribute-patterns",
          "-idirafter", os.path.join(HERE, "zim_reader", "target_include")]

USERIMG_OFF, USERIMG_LEN, BASE_VA, CRC_OFF = 966872, 16773120, 0x88000000, 2120

EPUB_VA, EPUB_END = 0x88EC0100, 0x88ED8000      # games hook at 0x88ED8000
GAMES_VA = 0x88ED8000
OLDMAPS_VA, OLDMAPS_END = 0x88EDA000, 0x88EDC000
NET_VA, NET_END = 0x88EDC000, 0x88EDD000
MAPS_VA, MAPS_END = 0x88EDD000, 0x88EE0000      # former Tools cave
PDF_VA, PDF_END = 0x88EE0000, 0x88EE4000

MENU_HOOK_PTR, LABEL_HOOK_PTR = 0x88E6811C, 0x88EF40C4
MAIN_ITEMS, MAIN_COUNT, SLOT = 0x88D87BF0, 0x881404AC, 40
SET_ITEMS, SET_COUNT = 0x88F0C700, 0x88140490

SITE_DIAL, SITE_ENTRY, SITE_SEARCH = 0x88AF3972, 0x88678D0A, 0x88B75B5E
BRW_ACCESSPAGE = 0x880A62A6
BT_SNIFF_SITE, BT_SCO_FN = 0x8801694E, 0x880168E0
BT_DATA_PATCHES = [   # (va, original, new, what) — fixes_patch v18 (+ v19 HCI fix)
    (0x88563070, "0120", "0020", "A2DP 8 s timeout flag -> 0"),
    (0x885630E8, "39d0", "31d0", "A2dpSendData: free packet on BT_NORESOURCES"),
    (0x88016A8C, "23d9", "00bf", "reset_sniff_timer: exit sniff regardless of min_interval"),
    (0x8856A870, "8161", "00bf", "HCI_ALLOC: stop leaking hci_queue+0x18 (v19)"),
]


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
def w32(pac, va, v): struct.pack_into("<I", pac, off(va), v)


def enc_branch(src, dst, link):
    d = dst - (src + 4)
    if not (-(1 << 24) <= d < (1 << 24)) or d & 1:
        die(f"branch {src:#x}->{dst:#x} out of range")
    imm = d & 0x1FFFFFF
    S, I1, I2 = (imm >> 24) & 1, (imm >> 23) & 1, (imm >> 22) & 1
    J1, J2 = (~(I1 ^ S)) & 1, (~(I2 ^ S)) & 1
    return struct.pack("<HH", 0xF000 | (S << 10) | ((imm >> 12) & 0x3FF),
                       (0xD000 if link else 0x9000) | (J1 << 13) | (J2 << 11) | ((imm >> 1) & 0x7FF))


def patch(pac, va, old, new, what, log):
    cur = bytes(pac[off(va):off(va) + len(old)])
    if cur != old:
        die(f"{what}: {va:#x} holds {cur.hex()}, expected {old.hex()}")
    pac[off(va):off(va) + len(new)] = new
    log.append(f"PATCH {va:#010x} {old.hex()} -> {new.hex()}  {what}")


def syms_of(elf):
    out = {}
    for line in subprocess.check_output([NM, elf], text=True, encoding="utf-8", errors="replace").splitlines():
        p = line.split()
        if len(p) == 3:
            out[p[2]] = int(p[0], 16) & ~1
    return out


def objcopy(elf, sec, binf):
    subprocess.check_call([OBJCOPY, "-O", "binary", "-j", sec, elf, binf])
    return open(binf, "rb").read()


def build_all():
    os.makedirs(BUILD, exist_ok=True)
    net_d, maps_d, ep_d = (os.path.join(HERE, d) for d in ("netapps_app", "israel_maps", "epub_reader_v2"))
    # netapps
    elf = os.path.join(BUILD, "netapps.elf")
    subprocess.check_call([GCC, *CFLAGS, f"-Wa,--defsym,MAPS_VA={MAPS_VA:#x}", "-T", os.path.join(net_d, "linker.ld"),
                           os.path.join(net_d, "entry.S"), os.path.join(net_d, "netapps.c"), "-lgcc", "-o", elf])
    net = objcopy(elf, ".text", os.path.join(BUILD, "netapps.bin")), syms_of(elf)
    # maps
    elf = os.path.join(BUILD, "maps.elf")
    subprocess.check_call([GCC, *CFLAGS, "-T", os.path.join(maps_d, "linker_v21.ld"),
                           os.path.join(maps_d, "entry.S"), os.path.join(maps_d, "maps_ui.c"), "-lgcc", "-o", elf])
    maps = objcopy(elf, ".text", os.path.join(BUILD, "maps.bin")), syms_of(elf)
    # EPUB + PDF + DOC/DOCX/TXT/RTF/HTML
    pdf_o = os.path.join(BUILD, "pdf.o")
    doc_o = os.path.join(BUILD, "doc_formats.o")
    subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(ep_d, "pdf.c"), "-o", pdf_o])
    subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(ep_d, "doc_formats.c"), "-o", doc_o])
    elf = os.path.join(BUILD, "epub_pdf.elf")
    subprocess.check_call([GCC, *CFLAGS, "-T", os.path.join(ep_d, "linker_v21.ld"),
                           *[os.path.join(ep_d, s) for s in ("entry.S", "util.c", "inflate.c", "epub.c", "epub_ui.c")],
                           pdf_o, doc_o, "-lgcc", "-o", elf])
    ep = (objcopy(elf, ".text", os.path.join(BUILD, "epub.bin")),
          objcopy(elf, ".pdf", os.path.join(BUILD, "pdf.bin")),
          objcopy(elf, ".doc", os.path.join(BUILD, "doc.bin")), syms_of(elf))
    # alignment rule of the reader (SCTLR.A = 1): rd16/rd32/d_rd16/d_rd32 must stay byte loads
    dis = subprocess.check_output([os.path.join(TC, "arm-none-eabi-objdump.exe"), "-d", elf], text=True, encoding="utf-8", errors="replace")
    for fn in ("rd16", "rd32", "d_rd16", "d_rd32"):
        body = dis.split(f"<{fn}>:", 1)
        if len(body) == 2:
            first = body[1].split("\n\n", 1)[0]
            if "ldr\t" in first or "ldrh\t" in first:
                die(f"{fn} uses word/halfword loads")
    return net, maps, ep


def put(pac, va, end, code, name, log):
    if va + len(code) > end:
        die(f"{name}: {len(code)} B does not fit {va:#x}..{end:#x}")
    pac[off(va):off(end)] = bytes(end - va)
    pac[off(va):off(va) + len(code)] = code
    log.append(f"CODE  {va:#010x} {len(code):6d} B / {end - va} B  {name}")


def main():
    raw = open(BASE, "rb").read()
    if hashlib.sha256(raw).hexdigest() != BASE_SHA:
        die("base PAC is not the expected v20 file")
    pac = bytearray(raw)
    log = []

    (net, nsym), (maps, msym), (epub, pdf, doc, esym) = build_all()
    if nsym["NetMenuHook"] != NET_VA or nsym["NetLabelHook"] != NET_VA + 0x20:
        die("netapps hook offsets")
    if msym["Maps_Entry"] != MAPS_VA or msym["MapsLabelHook"] != MAPS_VA + 0x20:
        die("maps hook offsets")
    if esym["EpubMenuHook"] != EPUB_VA:
        die("EPUB hook offset")

    # ---------------- preconditions (v20 layout) ----------------
    if r32(pac, MENU_HOOK_PTR) != 0x88EDD001 or r32(pac, LABEL_HOOK_PTR) != 0x88EDD021:
        die("hook heads are not the v20 Tools hooks")
    main_ids = [r32(pac, MAIN_ITEMS + k * SLOT) for k in range(14)]
    if main_ids[10:14] != [0xB0C00, 0xB0D00, 0xB0F80, 0xB0F60] or r32(pac, MAIN_COUNT) != 14:
        die(f"main menu not as in v20: {[hex(x) for x in main_ids]}")
    if r32(pac, GAMES_VA + 0x18) != 0xB0C00 or r32(pac, GAMES_VA + 0x1C) != EPUB_VA | 1:
        die("games hook not where expected (0x88ED8000 -> EPUB)")
    for lo, hi in ((0x88ED5F94, EPUB_END), (PDF_VA, PDF_END), (0x88EDD800, MAPS_END)):
        if any(pac[off(lo):off(hi)]):
            die(f"cave {lo:#x}..{hi:#x} not empty")
    # nothing in the firmware may point into the newly used free space
    img = bytes(pac[USERIMG_OFF:USERIMG_OFF + USERIMG_LEN])
    mod_ranges = [(0x88EC0000, 0x88EE8000)]
    # 7 words that fall in these ranges sit inside high-entropy data (compressed
    # resources/bitmaps: none of their neighbours is a pointer); reviewed 2026-12-02
    known_data = {0x8819DF54, 0x8822727C, 0x886C5320, 0x887DC540, 0x88D1654C, 0x88DEB858, 0x88FC79E0}
    for k in range(0, len(img) - 3, 2):
        v = int.from_bytes(img[k:k + 4], "little")
        if (0x88ED5F94 <= v < EPUB_END) or (PDF_VA <= v < PDF_END) or (0x88EDD800 <= v < MAPS_END):
            va = BASE_VA + k
            if not any(a <= va < b for a, b in mod_ranges) and k % 4 == 0 and va not in known_data:
                die(f"firmware word at {va:#x} points into a cave ({v:#x})")

    # ---------------- code caves ----------------
    put(pac, EPUB_VA, EPUB_END, epub, "EPUB/PDF reader (main)", log)
    put(pac, PDF_VA, PDF_END, pdf, "PDF engine", log)
    put(pac, OLDMAPS_VA, OLDMAPS_END, doc, "DOC/DOCX/TXT/RTF/HTML engine", log)
    put(pac, NET_VA, NET_END, net, "netapps v21", log)
    put(pac, MAPS_VA, MAPS_END, maps, "Israel maps + chooser", log)

    # ---------------- hook chain ----------------
    w32(pac, MENU_HOOK_PTR, NET_VA | 1)
    w32(pac, LABEL_HOOK_PTR, (NET_VA + 0x20) | 1)
    log.append(f"PTR   {MENU_HOOK_PTR:#x} -> {NET_VA | 1:#x}, {LABEL_HOOK_PTR:#x} -> {(NET_VA + 0x20) | 1:#x}")

    # ---------------- menu "כלים": drop Tools + Browser rows, restore EPUB row ----------------
    item = bytearray(pac[off(MAIN_ITEMS + 11 * SLOT):off(MAIN_ITEMS + 12 * SLOT)])   # Maps row: same softkeys/icons
    struct.pack_into("<I", item, 0x00, 0xB0B00)
    struct.pack_into("<I", item, 0x14, 0x4000F001)
    pac[off(MAIN_ITEMS + 12 * SLOT):off(MAIN_ITEMS + 13 * SLOT)] = item
    pac[off(MAIN_ITEMS + 13 * SLOT):off(MAIN_ITEMS + 14 * SLOT)] = bytes(SLOT)
    # Move Games (0xB0C00, slot 10) to slot 0 (top of main menu)
    games_slot = bytes(pac[off(MAIN_ITEMS + 10 * SLOT):off(MAIN_ITEMS + 11 * SLOT)])
    for k in range(10, 0, -1):
        pac[off(MAIN_ITEMS + k * SLOT):off(MAIN_ITEMS + (k + 1) * SLOT)] = pac[off(MAIN_ITEMS + (k - 1) * SLOT):off(MAIN_ITEMS + k * SLOT)]
    pac[off(MAIN_ITEMS):off(MAIN_ITEMS + SLOT)] = games_slot
    w32(pac, MAIN_COUNT, 13)
    log.append("MENU  כלים: Games moved to slot0, slot12 EPUB/PDF (0xB0B00), count 13")
    # Remove item #6 (0xB0F20 mobile data) from Settings (0x88F0C700, count 12 -> 11)
    for k in range(5, 11):
        pac[off(SET_ITEMS + k * SLOT):off(SET_ITEMS + (k + 1) * SLOT)] = pac[off(SET_ITEMS + (k + 1) * SLOT):off(SET_ITEMS + (k + 2) * SLOT)]
    pac[off(SET_ITEMS + 11 * SLOT):off(SET_ITEMS + 12 * SLOT)] = bytes(SLOT)
    w32(pac, SET_COUNT, 11)
    log.append("MENU  הגדרות: removed slot5 Mobile Data (0xB0F20), count 12 -> 11")

    # ---------------- firmware patches ----------------
    patch(pac, SITE_DIAL, bytes.fromhex("2de9f05f"), enc_branch(SITE_DIAL, nsym["DialHook"], False),
          "dialer special-code lookup -> DialHook", log)
    patch(pac, SITE_ENTRY, bytes.fromhex("2de9f041"), enc_branch(SITE_ENTRY, nsym["EntryGate"], False),
          "Dorado Entry -> EntryGate", log)
    patch(pac, SITE_SEARCH, enc_branch(SITE_SEARCH, BRW_ACCESSPAGE, True), enc_branch(SITE_SEARCH, nsym["SearchWrap"], True),
          "BRW_AccessPage call -> SearchWrap", log)
    patch(pac, BT_SNIFF_SITE, enc_branch(BT_SNIFF_SITE, BT_SCO_FN, True), enc_branch(BT_SNIFF_SITE, nsym["BtCheckScoOrA2dp"], True),
          "BT sniff_timeout also checks A2DP (v18)", log)
    for va, a, b, what in BT_DATA_PATCHES:
        patch(pac, va, bytes.fromhex(a), bytes.fromhex(b), "BT " + what, log)

    c1, c2 = crc16(pac[:CRC_OFF]), crc16(pac[CRC_OFF + 4:])
    struct.pack_into("<HH", pac, CRC_OFF, c1, c2)
    open(OUT, "wb").write(pac)
    for line in log:
        print(line)
    print(f"wrote {OUT}  CRC1=0x{c1:04x} CRC2=0x{c2:04x}")
    print("sha256", hashlib.sha256(pac).hexdigest())


if __name__ == "__main__":
    main()
