"""
Build v23 = everything in v21 + games v22 + File Reader v23 + SMS auto-signature fix.
(the input PAC is never modified; tfload.pac is not used)

Input : Downloads\\TEST_6_holybooks_plus_epub_v20_browser_data.pac   (sha256 checked, same base as build_v21)
Output: Downloads\\TEST_6_holybooks_plus_epub_v23.pac

Steps
  1. all v21 changes, unchanged and from the current sources (build_v21.py helpers):
     netapps (quick menu #0537701349#), maps, menu tables (Games -> slot 0, EPUB row,
     Mobile-data row removed from Settings), dialer/Dorado/search/BT patches
  2. games v22 (build_v22.build(): G0 0x88ED8000, G1 0x88ED6200, G2 0x88EE2500)
  3. File Reader v23 (epub_reader_v2/linker_v23.ld):
       main (+ PDF engine) 0x88EC0100..0x88ED4400, DOC engine 0x88ED4400..0x88ED6200,
       scanned-page decoders (JPEG / CCITT G4 / Flate) 0x88EE0000..0x88EE2500
  4. SMS: the new editor's send path (0x880C5436 "send -> choose recipients") built the message
     body WITHOUT the auto-signature (bl 0x880C53F2); it now calls the firmware's own
     "body + signature" builder 0x880C54F4, exactly like the old editor's send path.
     The signature hooks (b.w at 0x885EE83E / 0x885EE7F6 -> util.c) are re-encoded from symbols.
  5. pointer / branch scans, cave overlap checks, CRC1/CRC2
"""
import hashlib, os, shutil, struct, subprocess, sys

import build_v21 as b21
import build_v22 as b22

HERE = b21.HERE
OUT = os.path.join(b21.DL, "TEST_6_holybooks_plus_epub_v23.pac")
BUILD = os.path.join(HERE, "build_v23")
die, off, r32, w32, enc_branch, patch, put, crc16 = (b21.die, b21.off, b21.r32, b21.w32, b21.enc_branch,
                                                     b21.patch, b21.put, b21.crc16)
GCC, CFLAGS, objcopy, syms_of = b21.GCC, b21.CFLAGS, b21.objcopy, b21.syms_of

RD_MAIN = (0x88EC0100, 0x88ED4400)
RD_DOC = (0x88ED4400, 0x88ED6200)
RD_PDF = (0x88EE0000, 0x88EE2500)       # v23: scanned-page decoders (the PDF engine moved to RD_MAIN)
NET = (0x88EDC000, 0x88EDD100)    # v23: +256 B for the quick menu
MAPS = (0x88EDD100, 0x88EE0000)
GAMES = b22.CAVES           # .text G0 0x88ED8000.., .text1 G1 0x88ED6200.., .text2 G2 0x88EE2500..

# SMS
SMS_SITE, SMS_PLAIN, SMS_WITH_SIG = 0x880C543A, 0x880C53F2, 0x880C54F4
SMS_FONT_TABLE = 0x88FA259F
SIG_HOOKS = {0x885EE83E: ("SmsSetAutoSignatureHook", 0x88EC0576), 0x885EE7F6: ("SmsAutoSigStatusHook", 0x88EC05BC)}


def dec_branch(pac, va):
    """target of a Thumb-2 BL/B.W at va, or None"""
    h1, h2 = struct.unpack_from("<HH", pac, off(va))
    if (h1 & 0xF800) != 0xF000 or (h2 & 0xD000) not in (0xD000, 0x9000):
        return None
    S = (h1 >> 10) & 1
    J1, J2 = (h2 >> 13) & 1, (h2 >> 11) & 1
    I1, I2 = (~(J1 ^ S)) & 1, (~(J2 ^ S)) & 1
    imm = (S << 24) | (I1 << 23) | (I2 << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    if S:
        imm -= 1 << 25
    return va + 4 + imm, bool(h2 & 0x4000)


def build_reader():
    os.makedirs(BUILD, exist_ok=True)
    ep_d = os.path.join(HERE, "epub_reader_v2")
    if os.name == "nt" or not os.path.exists(os.path.join(ep_d, "fonts_blob.h")):
        subprocess.check_call([sys.executable, "-I", os.path.join(ep_d, "gen_fonts.py")])
    pdf_o, doc_o, img_o = (os.path.join(BUILD, n) for n in ("pdf.o", "doc_formats.o", "img_dec.o"))
    subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(ep_d, "pdf.c"), "-o", pdf_o])
    subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(ep_d, "img_dec.c"), "-o", img_o])
    subprocess.check_call([GCC, *CFLAGS, "-c", os.path.join(ep_d, "doc_formats.c"), "-o", doc_o])
    elf = os.path.join(BUILD, "reader.elf")
    subprocess.check_call([GCC, *CFLAGS, "-T", os.path.join(ep_d, "linker_v23.ld"),
                           *[os.path.join(ep_d, s) for s in ("entry.S", "util.c", "inflate.c", "epub.c", "epub_ui.c")],
                           pdf_o, doc_o, img_o, "-lgcc", "-o", elf])
    objdump = shutil.which("arm-none-eabi-objdump") or os.path.join(b21.TC, "arm-none-eabi-objdump.exe")
    dis = subprocess.check_output([objdump, "-d", elf], text=True,
                                  encoding="utf-8", errors="replace")
    for fn in ("rd16", "rd32", "d_rd16", "d_rd32"):
        body = dis.split(f"<{fn}>:", 1)
        if len(body) == 2 and ("ldr\t" in body[1].split("\n\n", 1)[0] or "ldrh\t" in body[1].split("\n\n", 1)[0]):
            die(f"{fn} uses word/halfword loads")
    return (objcopy(elf, ".text", os.path.join(BUILD, "reader.bin")), objcopy(elf, ".pdf", os.path.join(BUILD, "pdf.bin")),
            objcopy(elf, ".doc", os.path.join(BUILD, "doc.bin")), syms_of(elf))


def build_net_maps():
    os.makedirs(BUILD, exist_ok=True)
    net_d, maps_d = os.path.join(HERE, "netapps_app"), os.path.join(HERE, "israel_maps")
    elf = os.path.join(BUILD, "netapps.elf")
    subprocess.check_call([GCC, *CFLAGS, f"-Wa,--defsym,MAPS_VA={MAPS[0]:#x}", "-T", os.path.join(net_d, "linker_v23.ld"),
                           os.path.join(net_d, "entry.S"), os.path.join(net_d, "netapps.c"), "-lgcc", "-o", elf])
    net = objcopy(elf, ".text", os.path.join(BUILD, "netapps.bin")), syms_of(elf)
    elf = os.path.join(BUILD, "maps.elf")
    subprocess.check_call([GCC, *CFLAGS, "-T", os.path.join(maps_d, "linker_v23.ld"),
                           os.path.join(maps_d, "entry.S"), os.path.join(maps_d, "maps_ui.c"), "-lgcc", "-o", elf])
    return net, (objcopy(elf, ".text", os.path.join(BUILD, "maps.bin")), syms_of(elf))


def main():
    raw = open(b21.BASE, "rb").read()
    if hashlib.sha256(raw).hexdigest() != b21.BASE_SHA:
        die("base PAC is not the expected v20 file")
    pac = bytearray(raw)
    log = []

    (net, nsym), (maps, msym) = build_net_maps()
    reader, pdf, doc, rsym = build_reader()
    gsym, gblobs, gworst = b22.build()
    if nsym["NetMenuHook"] != NET[0] or nsym["NetLabelHook"] != NET[0] + 0x20:
        die("netapps hook offsets")
    if msym["Maps_Entry"] != MAPS[0] or msym["MapsLabelHook"] != MAPS[0] + 0x20:
        die("maps hook offsets")
    if rsym["EpubMenuHook"] != RD_MAIN[0]:
        die("reader hook offset")
    if gsym["GamesMenuHook"] != 0x88ED8000 or gsym["GamesLabelHook"] != 0x88ED8020:
        die("games hook offsets")

    # ---------------- preconditions (v20 layout, as build_v21) ----------------
    if r32(pac, b21.MENU_HOOK_PTR) != 0x88EDD001 or r32(pac, b21.LABEL_HOOK_PTR) != 0x88EDD021:
        die("hook heads are not the v20 Tools hooks")
    main_ids = [r32(pac, b21.MAIN_ITEMS + k * b21.SLOT) for k in range(14)]
    if main_ids[10:14] != [0xB0C00, 0xB0D00, 0xB0F80, 0xB0F60] or r32(pac, b21.MAIN_COUNT) != 14:
        die("main menu not as in v20")
    for va, (name, v20_target) in SIG_HOOKS.items():
        t = dec_branch(pac, va)
        if not t or t[0] != v20_target or t[1]:
            die(f"SMS signature hook {va:#x} is not b.w {v20_target:#x}")
    if bytes(pac[off(SMS_SITE):off(SMS_SITE) + 4]) != enc_branch(SMS_SITE, SMS_PLAIN, True):
        die("SMS send path: bl 0x880C53F2 not found at 0x880C543A")

    # ---------------- caves: no overlap, inside the reviewed mod area ----------------
    regions = [("reader", RD_MAIN, reader), ("doc", RD_DOC, doc), ("pdf", RD_PDF, pdf), ("netapps", NET, net), ("maps", MAPS, maps)]
    regions += [("games" + sec, rng, gblobs[sec]) for sec, rng in GAMES.items()]
    spans = sorted((lo, hi, n) for n, (lo, hi), _ in regions)
    for (a0, a1, an), (b0, b1, bn) in zip(spans, spans[1:]):
        if a1 > b0:
            die(f"caves {an} and {bn} overlap")
    for n, (lo, hi), _ in regions:
        if lo < 0x88EC0100 or hi > 0x88EE4000:
            die(f"{n} outside the reviewed mod area")
    # nothing outside our mods may point into any cave (aligned words); same reviewed data words as v21/v22
    known = {0x8819DF54, 0x8822727C, 0x886C5320, 0x887DC540, 0x88D1654C, 0x88DEB858, 0x88FC79E0} | b22.KNOWN_DATA
    # reviewed 2026-12-03 (v23 scans the whole reader area, v21 only its new tail):
    #  - words inside compressed resources / 16-bit tables (neighbours are not pointers)
    known |= {0x88151F20, 0x88182044, 0x8818895C, 0x886ABF04, 0x886AED34, 0x886C4810, 0x886CABB4, 0x886F01C4,
              0x886F0C44, 0x8871F9D4, 0x88792968, 0x88A348E0, 0x88CEA66C, 0x88D4E230, 0x88DC4AF0, 0x88DF2830, 0x88DFF0B4}
    #  - 0x88E51210 / 0x88FA1F68: literals (-> 0x88EC4A09) of an old mod's gate 0x88E511F4 and of 0x88FA1F50;
    #    neither function has any caller or pointer, and 0x88EC4A08 was already mid-function in v20/v21
    known |= {0x88E51210, 0x88FA1F68}
    #  - the two menu hook heads (rewritten below to netapps)
    known |= {b21.MENU_HOOK_PTR, b21.LABEL_HOOK_PTR}
    img = bytes(pac[b21.USERIMG_OFF:b21.USERIMG_OFF + b21.USERIMG_LEN])
    for k in range(0, len(img) - 3, 4):
        v = int.from_bytes(img[k:k + 4], "little")
        if 0x88EC0100 <= v < 0x88EE4000:
            va = b21.BASE_VA + k
            if not (0x88EC0000 <= va < 0x88EE8000) and va not in known:
                die(f"firmware word at {va:#x} points into the mod area ({v:#x})")

    # ---------------- code ----------------
    for n, (lo, hi), code in regions:
        put(pac, lo, hi, code, n, log)
    # the reader cave now ends at 0x88ED4400: zero the rest of the old EPUB area below G1 is done by put();
    # old v16 games hub tail / old maps in G0 are overwritten by put(G0)

    # ---------------- hook chain + menus (identical to build_v21) ----------------
    w32(pac, b21.MENU_HOOK_PTR, NET[0] | 1)
    w32(pac, b21.LABEL_HOOK_PTR, (NET[0] + 0x20) | 1)
    MI, SL = b21.MAIN_ITEMS, b21.SLOT
    item = bytearray(pac[off(MI + 11 * SL):off(MI + 12 * SL)])
    struct.pack_into("<I", item, 0x00, 0xB0B00)
    struct.pack_into("<I", item, 0x14, 0x4000F001)
    # Remove Games (0xB0C00, slot 10) from Tools; shift Maps (slot 11) to slot 10, EPUB (0xB0B00) to slot 11
    pac[off(MI + 10 * SL):off(MI + 11 * SL)] = pac[off(MI + 11 * SL):off(MI + 12 * SL)]
    pac[off(MI + 11 * SL):off(MI + 12 * SL)] = item
    pac[off(MI + 12 * SL):off(MI + 14 * SL)] = bytes(2 * SL)
    w32(pac, b21.MAIN_COUNT, 12)
    # Put Games in Main Menu slot 5 (0x8842A328, replacing Profiles 0x40070090 / 0x8867943D) with custom 48x48 icon
    patch(pac, 0x8842A328, struct.pack("<I", 0x40070090), struct.pack("<I", 0x4000F002), "MainMenu[5] label -> Games", log)
    patch(pac, 0x8842A32C, struct.pack("<I", 0x400000D4), struct.pack("<I", 0x00000000), "MainMenu[5] icon -> custom", log)
    patch(pac, 0x8842A334, struct.pack("<I", 0x8867943D), struct.pack("<I", gsym["GamesHub_Open"] | 1), "MainMenu[5] cb -> GamesHub_Open", log)
    MAIN_ICO_SITES = (0x88FC1C32, 0x88FC1D4C, 0x88FC1F14, 0x88FC2036, 0x88FC21A4)
    for va in MAIN_ICO_SITES:
        patch(pac, va, enc_branch(va, 0x88FC14D8, True), enc_branch(va, gsym["MainMenu_LoadIconsHook"], True),
              f"MainMenu icon loader {va:#x} -> MainMenu_LoadIconsHook", log)
    SI = b21.SET_ITEMS
    for k in range(5, 11):
        pac[off(SI + k * SL):off(SI + (k + 1) * SL)] = pac[off(SI + (k + 1) * SL):off(SI + (k + 2) * SL)]
    pac[off(SI + 11 * SL):off(SI + 12 * SL)] = bytes(SL)
    w32(pac, b21.SET_COUNT, 11)
    log.append("MENU  Games slot0, EPUB row 0xB0B00 slot12, count 13; Settings: Mobile Data row removed, count 11")

    patch(pac, b21.SITE_DIAL, bytes.fromhex("2de9f05f"), enc_branch(b21.SITE_DIAL, nsym["DialHook"], False), "dialer -> DialHook", log)
    patch(pac, b21.SITE_ENTRY, bytes.fromhex("2de9f041"), enc_branch(b21.SITE_ENTRY, nsym["EntryGate"], False), "Dorado Entry -> EntryGate", log)
    patch(pac, b21.SITE_SEARCH, enc_branch(b21.SITE_SEARCH, b21.BRW_ACCESSPAGE, True), enc_branch(b21.SITE_SEARCH, nsym["SearchWrap"], True),
          "BRW_AccessPage -> SearchWrap", log)
    patch(pac, b21.BT_SNIFF_SITE, enc_branch(b21.BT_SNIFF_SITE, b21.BT_SCO_FN, True),
          enc_branch(b21.BT_SNIFF_SITE, nsym["BtCheckScoOrA2dp"], True), "BT sniff A2DP check", log)
    for va, a, b, what in b21.BT_DATA_PATCHES:
        patch(pac, va, bytes.fromhex(a), bytes.fromhex(b), "BT " + what, log)

    # ---------------- SMS ----------------
    for va, (name, v20_target) in SIG_HOOKS.items():
        patch(pac, va, enc_branch(va, v20_target, False), enc_branch(va, rsym[name], False), f"SMS hook -> {name}", log)
    patch(pac, SMS_SITE, enc_branch(SMS_SITE, SMS_PLAIN, True), enc_branch(SMS_SITE, SMS_WITH_SIG, True),
          "SMS send (new editor): body built with auto-signature (0x880C54F4)", log)
    patch(pac, SMS_FONT_TABLE, bytes.fromhex("211a1614"), bytes.fromhex("14141414"),
          "SMS chat bubble font: fixed 20px (was 33/26/22/20)", log)

    # ---------------- post checks ----------------
    if r32(pac, 0x88ED8000 + 0x18) != 0xB0C00 or r32(pac, 0x88ED8000 + 0x1C) != RD_MAIN[0] | 1:
        die("games hook does not chain to the reader")
    maps_code = bytes(pac[off(MAPS[0]):off(MAPS[1])])
    if struct.pack("<I", 0x88ED8001) not in maps_code or struct.pack("<I", 0x88ED8021) not in maps_code:
        die("maps hooks do not chain to the games hooks")
    # every BL/B.W that a mod planted in the firmware (= differs from the PAC before any mod cave,
    # read-only reference) and that lands in a cave must be one of the sites this build re-encoded
    ref_pac = os.path.join(b21.DL, "TEST_6_public_vaada_plus_holybooks_final.pac")
    ref_bin = os.path.join(HERE, "67885be3-006d-414d-bae0-3c52f5bd782b", "scratch", "unpacked", "EXEC_USER_IMAGE.bin")
    U, L = b21.USERIMG_OFF, b21.USERIMG_LEN
    img = bytes(pac[U:U + L])
    rimg = open(ref_pac, "rb").read()[U:U + L] if os.path.exists(ref_pac) else open(ref_bin, "rb").read()
    ours = {0x8801694E: nsym["BtCheckScoOrA2dp"], 0x885EE7F6: rsym["SmsAutoSigStatusHook"],
            0x885EE83E: rsym["SmsSetAutoSignatureHook"], 0x88678D0A: nsym["EntryGate"],
            0x88AF3972: nsym["DialHook"], 0x88B75B5E: nsym["SearchWrap"],
            **{va: gsym["MainMenu_LoadIconsHook"] for va in MAIN_ICO_SITES}}
    for k in range(0, L - 3, 2):
        va = b21.BASE_VA + k
        if 0x88EC0000 <= va < 0x88EE8000 or img[k:k + 4] == rimg[k:k + 4]:
            continue
        t = dec_branch(pac, va)
        if not t or not (0x88EC0100 <= t[0] < 0x88EE4000):
            continue
        if ours.get(va) != t[0]:
            die(f"planted branch at {va:#x} -> {t[0]:#x} is not one of the re-encoded hooks")
        log.append(f"XREF  {va:#x} -> {t[0]:#x} ok")
    log.append(f"STACK games largest frames: {gworst}")

    c1, c2 = crc16(pac[:b21.CRC_OFF]), crc16(pac[b21.CRC_OFF + 4:])
    struct.pack_into("<HH", pac, b21.CRC_OFF, c1, c2)
    open(OUT, "wb").write(pac)
    for line in log:
        print(line)
    print(f"wrote {OUT}  CRC1=0x{c1:04x} CRC2=0x{c2:04x}")
    print("sha256", hashlib.sha256(pac).hexdigest())


if __name__ == "__main__":
    main()
