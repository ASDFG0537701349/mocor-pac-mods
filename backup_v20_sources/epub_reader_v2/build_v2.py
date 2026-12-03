"""Build EPUB Reader v2 and patch it into a NEW PAC (input PAC is never modified).

usage: python -I build_v2.py [in.pac] [out.pac]
default in : Downloads\\TEST_6_holybooks_plus_epub_FIXED.pac  (phase-1 fixed image)
default out: Downloads\\TEST_6_holybooks_plus_epub_v2.pac
"""
import os, sys, struct, subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
GCC_DIR = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
DL = os.path.join(os.path.expanduser("~"), "Downloads")
IN_PAC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(DL, "TEST_6_holybooks_plus_epub_FIXED.pac")
OUT_PAC = sys.argv[2] if len(sys.argv) > 2 else os.path.join(DL, "TEST_6_holybooks_plus_epub_v2.pac")
BUILD = os.path.join(HERE, "build")

UI_OFF, UI_END, VA0 = 966872, 17739992, 0x88000000
CAVE, CAVE_END = 0x88EC0100, 0x88EE4000          # verified all-zero beyond the app
MENU_PTR, LABEL_PTR = 0x88E6811C, 0x88EF40C4      # hook-chain pointer slots
SMS_SET_SITE, SMS_STAT_SITE = 0x885EE83E, 0x885EE7F6


def crc_table():
    t = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
        t.append(c)
    return t
TBL = crc_table()
def crc16(b):
    c = 0
    for x in b:
        c = (c >> 8) ^ TBL[(c ^ x) & 0xFF]
    return c

def va2o(va):
    o = va - VA0
    assert 0x200 <= o < UI_END - UI_OFF, hex(va)
    return UI_OFF + o

def enc_bw(src, dst):
    off = dst - (src + 4)
    assert -(1 << 24) <= off < (1 << 24) and off % 2 == 0
    imm = off & 0x1FFFFFF
    S, I1, I2 = (imm >> 24) & 1, (imm >> 23) & 1, (imm >> 22) & 1
    J1, J2 = (~(I1 ^ S)) & 1, (~(I2 ^ S)) & 1
    return struct.pack("<HH", 0xF000 | (S << 10) | ((imm >> 12) & 0x3FF), 0x9000 | (J1 << 13) | (J2 << 11) | ((imm >> 1) & 0x7FF))

def dec_bw(b):
    h1, h2 = struct.unpack("<HH", b)
    assert (h1 & 0xF800) == 0xF000 and (h2 & 0xD000) == 0x9000, "not a B.W"
    S = (h1 >> 10) & 1; J1 = (h2 >> 13) & 1; J2 = (h2 >> 11) & 1
    I1, I2 = 1 ^ (J1 ^ S), 1 ^ (J2 ^ S)
    imm = (S << 24) | (I1 << 23) | (I2 << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    return imm - (1 << 25) if S else imm

def build():
    os.makedirs(BUILD, exist_ok=True)
    gcc = os.path.join(GCC_DIR, "arm-none-eabi-gcc.exe")
    elf, binf = os.path.join(BUILD, "epub_reader_v2.elf"), os.path.join(BUILD, "epub_reader_v2.bin")
    srcs = ["entry.S", "util.c", "inflate.c", "epub.c", "epub_ui.c"]
    subprocess.check_call([gcc, "-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-Os", "-Wall", "-Wextra", "-Werror",
                           "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
                           "-T", os.path.join(HERE, "linker.ld")] + [os.path.join(HERE, s) for s in srcs] +
                          ["-lgcc", "-o", elf])
    subprocess.check_call([os.path.join(GCC_DIR, "arm-none-eabi-objcopy.exe"), "-O", "binary", "-j", ".text", elf, binf])
    hdr = subprocess.check_output([os.path.join(GCC_DIR, "arm-none-eabi-objdump.exe"), "-h", elf], text=True)
    for sec in (".data", ".bss"):
        for line in hdr.splitlines():
            p = line.split()
            if len(p) > 2 and p[1] == sec:
                assert int(p[2], 16) == 0, f"{sec} must be empty (no writable globals)"
    # v4: the firmware runs with SCTLR.A=1 (alignment fault ON, kernel MMU init 0x814CC6A0).
    # rd16/rd32 must stay byte loads; a merged ldr/ldrh on a ZIP offset = data abort = reboot.
    dis = subprocess.check_output([os.path.join(GCC_DIR, "arm-none-eabi-objdump.exe"), "-d", elf], text=True)
    for fn in ("rd16", "rd32"):
        body = dis.split("<%s>:" % fn, 1)
        if len(body) == 2:
            first = body[1].split("\n\n", 1)[0]
            assert "ldrb" in first and not any(x in first for x in ("\tldr\t", "\tldrh\t")), fn + " must use byte loads only"
    syms = {}
    for line in subprocess.check_output([os.path.join(GCC_DIR, "arm-none-eabi-nm.exe"), elf], text=True).splitlines():
        p = line.split()
        if len(p) == 3: syms[p[2]] = int(p[0], 16)
    return open(binf, "rb").read(), syms

def main():
    code, syms = build()
    assert syms["EpubMenuHook"] == CAVE, "hooks must stay at the start of the cave"
    assert CAVE + len(code) <= CAVE_END, "binary exceeds the free cave"
    pac = bytearray(open(IN_PAC, "rb").read())
    c1, c2 = struct.unpack_from("<HH", pac, 2120)
    assert crc16(pac[:2120]) == c1 and crc16(pac[2124:]) == c2, "input PAC CRC mismatch"

    # current app region: verify it really is the EPUB app (menu hook at cave start) and that
    # everything we overwrite beyond the old app is still zero
    cur_menu = struct.unpack_from("<I", pac, va2o(MENU_PTR))[0]
    cur_label = struct.unpack_from("<I", pac, va2o(LABEL_PTR))[0]
    assert cur_menu == CAVE | 1 and cur_label == 0x88EC0121, "unexpected hook chain pointers"
    old_end = CAVE
    probe = va2o(CAVE)
    region = pac[probe: probe + (CAVE_END - CAVE)]
    nz = len(region.rstrip(b"\0"))
    old_end = CAVE + nz
    print(f"old app occupies {CAVE:#x}..{old_end:#x} ({nz} bytes); new app {len(code)} bytes")

    # SMS hook sites: decode current B.W targets (must point into the old app)
    for site in (SMS_SET_SITE, SMS_STAT_SITE):
        tgt = site + 4 + dec_bw(bytes(pac[va2o(site): va2o(site) + 4]))
        assert CAVE <= tgt < old_end, f"SMS site {site:#x} -> {tgt:#x} not in app"

    # write: clear old app area, place new code
    pac[probe: probe + nz] = b"\0" * nz
    pac[probe: probe + len(code)] = code
    struct.pack_into("<I", pac, va2o(MENU_PTR), syms["EpubMenuHook"] | 1)
    struct.pack_into("<I", pac, va2o(LABEL_PTR), syms["EpubLabelHook"] | 1)
    pac[va2o(SMS_SET_SITE): va2o(SMS_SET_SITE) + 4] = enc_bw(SMS_SET_SITE, syms["SmsSetAutoSignatureHook"] & ~1)
    pac[va2o(SMS_STAT_SITE): va2o(SMS_STAT_SITE) + 4] = enc_bw(SMS_STAT_SITE, syms["SmsAutoSigStatusHook"] & ~1)

    struct.pack_into("<HH", pac, 2120, crc16(pac[:2120]), crc16(pac[2124:]))
    if os.path.exists(OUT_PAC):
        bak = OUT_PAC + ".prev"
        if not os.path.exists(bak): os.replace(OUT_PAC, bak)
    open(OUT_PAC, "wb").write(pac)
    chk = open(OUT_PAC, "rb").read()
    a, b = struct.unpack_from("<HH", chk, 2120)
    assert crc16(chk[:2120]) == a and crc16(chk[2124:]) == b and len(chk) == len(pac)
    print(f"wrote {OUT_PAC}  CRC1={a:#06x} CRC2={b:#06x}")
    print("symbols:", {k: hex(v) for k, v in syms.items() if k in ("EpubMenuHook", "EpubLabelHook", "SmsSetAutoSignatureHook", "SmsAutoSigStatusHook")})

if __name__ == "__main__":
    main()
