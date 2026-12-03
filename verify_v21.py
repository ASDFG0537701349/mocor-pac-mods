"""Verify v21: static layout + emu2 integration tests through the real hook chains."""
import bisect, hashlib, os, shutil, struct, subprocess, sys, zlib
sys.stdout.reconfigure(encoding="utf-8")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "firmware_notes_epub_v2", "emu2"))
import emu as emumod
from emu import Emu, Fault

DL = os.path.join(os.path.expanduser("~"), "Downloads")
PAC = os.path.join(DL, "TEST_6_holybooks_plus_epub_v21.pac")
BASE = os.path.join(DL, "backup_before_v20", "TEST_6_holybooks_plus_epub_v20_browser_data.pac")
TFLOAD = os.path.join(DL, "tfload.pac")
TFLOAD_SHA = "e516284c40be8372d89b225dde8073fee947c866143bd66221fc7a5324ce1125"
BUILD = os.path.join(HERE, "build_v21")
SIM = os.path.join(HERE, "build_v21", "sim")
REAL_MAP = os.path.join(HERE, "israel_maps", "simM", "E", "israel.map")
NM = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-nm.exe"
U0, VA0 = 966872, 0x88000000
fails = []


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)[:400]))
    if not cond:
        fails.append(name)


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


def syms(elf):
    out = {}
    for line in subprocess.check_output([NM, elf], text=True).splitlines():
        p = line.split()
        if len(p) == 3:
            out[p[2]] = int(p[0], 16) & ~1
    return out


def dec_branch(b, src):
    h1, h2 = struct.unpack("<HH", b)
    S = (h1 >> 10) & 1; J1 = (h2 >> 13) & 1; J2 = (h2 >> 11) & 1
    I1, I2 = 1 ^ (J1 ^ S), 1 ^ (J2 ^ S)
    imm = (S << 24) | (I1 << 23) | (I2 << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    if S: imm -= 1 << 25
    return src + 4 + imm, bool(h2 & 0x4000)


d = open(PAC, "rb").read()
b = open(BASE, "rb").read()
o = lambda va: U0 + va - VA0
u32 = lambda buf, va: struct.unpack_from("<I", buf, o(va))[0]
NS = syms(os.path.join(BUILD, "netapps.elf"))
ES = syms(os.path.join(BUILD, "epub_pdf.elf"))

# =============================== static ===============================
c1, c2 = struct.unpack_from("<HH", d, 2120)
check("CRC1 valid", c1 == crc16(d[:2120]), hex(c1))
check("CRC2 valid", c2 == crc16(d[2124:]), hex(c2))
check("size equals base (48MB layout kept)", len(d) == len(b))
check("tfload.pac untouched", hashlib.sha256(open(TFLOAD, "rb").read()).hexdigest() == TFLOAD_SHA)

ALLOWED = [(0x88EC0100, 0x88ED8000), (0x88EDA000, 0x88EE4000),                     # caves
           (0x88D87BF0 + 12 * 40, 0x88D87BF0 + 14 * 40), (0x881404AC, 0x881404B0),  # menu
           (0x88E6811C, 0x88E68120), (0x88EF40C4, 0x88EF40C8),                      # hook heads
           (0x88AF3972, 0x88AF3976), (0x88678D0A, 0x88678D0E), (0x88B75B5E, 0x88B75B62),
           (0x8801694E, 0x88016952), (0x88016A8C, 0x88016A8E), (0x88563070, 0x88563072),
           (0x885630E8, 0x885630EA), (0x8856A870, 0x8856A872)]
runs, i = [], 0
while i < len(d):
    if d[i] != b[i]:
        j = i
        while j < len(d) and d[j] != b[j]:
            j += 1
        runs.append((i, j)); i = j
    else:
        i += 1
outside = [(hex(s), hex(e)) for s, e in runs if not (2120 <= s and e <= 2124)
           and not any(a <= VA0 + s - U0 and VA0 + e - U0 <= z for a, z in ALLOWED)]
check("only planned byte ranges changed", not outside, outside[:6])
check("no partition other than UserImg changed", all(U0 <= s or 2120 <= s < 2124 for s, _ in runs))

main_ids = [u32(d, 0x88D87BF0 + k * 40) for k in range(13)]
check("כלים: count 13 (14 - Tools - Browser + EPUB/PDF)", u32(d, 0x881404AC) == 13)
check("כלים: no Tools (0xB0F80) row", 0xB0F80 not in main_ids, [hex(x) for x in main_ids])
check("כלים: no Browser (0xB0F60/0xB0E00) row", 0xB0F60 not in main_ids and 0xB0E00 not in main_ids)
check("כלים: EPUB/PDF row 0xB0B00 / label 0x4000F001", main_ids[12] == 0xB0B00 and u32(d, 0x88D87BF0 + 12 * 40 + 0x14) == 0x4000F001)
check("כלים: no empty row inside count", all(main_ids) and all(u32(d, 0x88D87BF0 + k * 40 + 0x14) for k in range(13)))
check("כלים: rows 0..11 unchanged", d[o(0x88D87BF0):o(0x88D87BF0 + 12 * 40)] == b[o(0x88D87BF0):o(0x88D87BF0 + 12 * 40)])
check("כלים: row after the list cleared", not any(d[o(0x88D87BF0 + 13 * 40):o(0x88D87BF0 + 14 * 40)]))
check("other groups' rows (slot 14+) untouched", d[o(0x88D87BF0 + 14 * 40):o(0x88D87BF0 + 16 * 40)] == b[o(0x88D87BF0 + 14 * 40):o(0x88D87BF0 + 16 * 40)])
check("Settings group unchanged (data switch row kept)", d[o(0x88F0C700):o(0x88F0C700 + 15 * 40)] == b[o(0x88F0C700):o(0x88F0C700 + 15 * 40)]
      and u32(d, 0x88140490) == 12)
check("hook heads -> netapps", u32(d, 0x88E6811C) == 0x88EDC001 and u32(d, 0x88EF40C4) == 0x88EDC021)
for site, name, link in ((0x88AF3972, "DialHook", False), (0x88678D0A, "EntryGate", False),
                         (0x88B75B5E, "SearchWrap", True), (0x8801694E, "BtCheckScoOrA2dp", True)):
    tgt, isl = dec_branch(d[o(site):o(site) + 4], site)
    check(f"{site:#x} {'bl' if link else 'b.w'} -> {name}", tgt == NS[name] and isl == link, hex(tgt))
check("Tools cave code gone (no 0xB0F80 handler bytes)", b"\x80\x0f\x0b\x00" not in d[o(0x88EC0100):o(0x88EE4000)])
check("tfload-only components not imported (UserImg size/layout same)", len(d) == len(b))

# =============================== emulator ===============================
class St:
    pass


def alloc(e, size, data=b""):
    base = (e.heap_ptr + e.RZ + 7) & ~7
    e.heap_ptr = base + size + e.RZ
    e.mu.mem_write(base - e.RZ, emumod.RZB + bytes(size) + emumod.RZB)
    e.blocks[base] = size; bisect.insort(e._bases, base)
    if data:
        e.mu.mem_write(base, data)
    return base


def cstr(e, p, n=2000):
    raw = bytes(e.mu.mem_read(p, n))
    return raw.split(b"\0", 1)[0]


def new(lang=18, gprs=0, sim=None):
    e = Emu(PAC, sim or SIM, fast=True, log=lambda *a: None)
    e.rom0 = bytes(e.mu.mem_read(0x88000000, 0x1000000))
    st = St(); st.gprs = gprs; st.sets = []; st.permit = 0; st.alerts = []; st.access = []; st.sco = 0
    e.add_stub(0x88B2EAE6, lambda: e.ret(st.gprs))
    def s_set():
        st.sets.append(e.r(0)); st.gprs = e.r(0); e.ret(1)
    e.add_stub(0x88B2ED04, s_set)
    def s_permit():                       # first call inside Entry, reached only through the gate
        st.permit += 1; e.ret(0)          # 0 -> Entry returns 1 cleanly
    e.add_stub(0x88B7B46A, s_permit)
    e.add_stub(0x88365208, lambda: e.ret(0x00777777))
    e.add_stub(0x883665BE, lambda: e.ret(lang))
    def s_alert():
        st.alerts.append(e.r(0)); e.ret(0)
    e.add_stub(0x88B47CC4, s_alert)
    def s_access():
        st.access.append((e.r(1), cstr(e, e.r(1)) if e.r(1) else None)); e.ret(0)
    e.add_stub(0x880A62A6, s_access)
    e.add_stub(0x880168E0, lambda: e.ret(st.sco))
    def s_bzero():                        # ARM veneer 0x880A1D84 (r0 = dst, r1 = len), used inside Entry
        e.mu.mem_write(e.r(0), bytes(e.r(1))); e.ret(0)
    e.add_stub(0x880A1D84, s_bzero)
    e.add_stub(0x880A1D44, lambda: e.ret(0))      # SCI_TRACE veneer (log only)
    def s_strlen():                       # ARM veneer 0x880A1D94 -> kernel strlen
        e.ret(len(cstr(e, e.r(0))))
    e.add_stub(0x880A1D94, s_strlen)
    def s_strncmp():                      # ARM veneer 0x880A1D1C -> kernel strncmp(a, b, n)
        a_, b_, n_ = bytes(e.mu.mem_read(e.r(0), e.r(2))), bytes(e.mu.mem_read(e.r(1), e.r(2))), e.r(2)
        e.ret(0 if a_ == b_ else 1)
    e.add_stub(0x880A1D1C, s_strncmp)
    e.st = st
    return e


def label(e, tid, head=0x88EF4098):
    buf = 0x66000800
    e.mu.mem_write(buf, bytes(8))
    r = e.call(head | 1, tid, buf)
    ptr, ln = e.rd32(buf), struct.unpack("<H", e.mu.mem_read(buf + 4, 2))[0]
    s = "".join(chr(struct.unpack("<H", e.mu.mem_read(ptr + 2 * k, 2))[0]) for k in range(ln)) if ptr else None
    return r, s


def rom_ok(e):
    return bytes(e.mu.mem_read(0x88000000, 0x1000000)) == e.rom0


def dial(e, code):
    s = alloc(e, 64, code.encode() + b"\0")
    ids = alloc(e, 8)
    r = e.call(0x88AF3972, s, len(code), ids, ids + 4)
    return r, e.rd32(ids), e.rd32(ids + 4)


MENU_HEAD = 0x88EBEC48
os.makedirs(SIM, exist_ok=True)
for dr in ("D", "E"):
    os.makedirs(os.path.join(SIM, dr), exist_ok=True)

try:
    # ---------------- mobile data switch ----------------
    e = new(gprs=0)
    check("data: menu item handled", e.call(MENU_HEAD | 1, 0, 0, 0xB0F20) == 1)
    check("data: ON -> Set(1)=OFF", e.st.sets == [1], e.st.sets)
    check("data: repaint posted", (0x00777777, 0xF024) in e.posted)
    e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("data: OFF -> Set(0)=ON", e.st.sets == [1, 0], e.st.sets)
    e.st.gprs = 2; e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("data: unknown NV value treated as OFF -> Set(0)", e.st.sets[-1] == 0)
    e = new(lang=18, gprs=0)
    check("data label HE on", label(e, 0x4000F006)[1] == "נתונים ניידים: פועל")
    e.st.gprs = 1
    check("data label HE off (external change)", label(e, 0x4000F006)[1] == "נתונים ניידים: כבוי")
    e2 = new(lang=0, gprs=1)
    check("data label EN off", label(e2, 0x4000F006)[1] == "Mobile data: Off")
    check("data-off alert text HE", label(e, 0x4000F007)[1] == "נתונים ניידים כבויים. יש להפעיל בהגדרות", label(e, 0x4000F007))
    r, s = label(e, 0x4000F003)
    check("maps label (chain -> maps @0x88EDD020)", s == "מפות ישראל", s)
    r, s = label(e, 0x4000F001)
    check("EPUB label reachable through chain", r == 1 and s, s)
    r, s = label(e, 0x4000F004)
    check("old browser label 0x4000F004 no longer produced by mods", s != "דפדפן", s)
    check("ROM untouched", rom_ok(e))

    # ---------------- menus ----------------
    for mid, what in ((0xB0F80, "Tools"), (0xB0F60, "Browser")):
        e = new()
        e.call(MENU_HEAD | 1, 0, 0, mid)
        check(f"menu {what} id {mid:#x} has no handler any more", not e.wins and e.st.permit == 0, list(e.wins))
    e = new(); e.call(MENU_HEAD | 1, 0, 0, 0xB0B00)
    check("menu EPUB/PDF row opens the reader", 0x00330077 in e.wins, [hex(w) for w in e.wins])
    e = new(); e.call(MENU_HEAD | 1, 0, 0, 0xB0C00)
    check("menu Games still opens", 0x00330078 in e.wins, [hex(w) for w in e.wins])
    e = new(); e.call(MENU_HEAD | 1, 0, 0, 0xB0D00)
    check("menu Maps opens (relocated)", 0x00330079 in e.wins, [hex(w) for w in e.wins])

    # ---------------- dialer code / browser gate ----------------
    e = new(gprs=0)
    r, i1, t1 = dial(e, "#0537701349#")
    check("dial #0537701349#: recognised (ret 1, id 0x7FFF)", r == 1 and i1 == 0x7FFF and t1 == 0, (r, hex(i1), t1))
    check("dial (data ON): browser Entry passes the gate once", e.st.permit == 1 and not e.st.alerts, (e.st.permit, e.st.alerts))
    e.call(0x88AF39F0, 0x7FFF)   # what the dialer does next with the id
    check("dialer dispatch of id 0x7FFF is a no-op", e.st.permit == 1 and rom_ok(e))
    e = new(gprs=1)
    dial(e, "#0537701349#")
    check("dial (data OFF): no browser, alert 0x4000F007", e.st.permit == 0 and e.st.alerts == [0x4000F007], (e.st.permit, e.st.alerts))
    e = new(gprs=0)
    r, _, _ = dial(e, "#0537701348#")
    check("other code: falls through to stock lookup (not found)", r == 0 and e.st.permit == 0, r)
    r, i1, _ = dial(e, "*#66#")          # entry 0 of the stock table 0x88694B10
    check("stock code *#66# still recognised by stock table", r == 1 and i1 != 0x7FFF, (r, hex(i1)))
    r, _, _ = dial(e, "#0537701349")
    check("partial code is ignored", r == 0 and e.st.permit == 0)
    p = alloc(e, 64)
    check("Entry without token is refused (ret 1)", e.call(0x88678D0A, p) == 1 and e.st.permit == 0)
    check("Entry(NULL) refused", e.call(0x88678D0A, 0) == 1 and e.st.permit == 0)
    e.mu.mem_write(p + 0x3C, struct.pack("<I", 0x4E524257))
    e.call(0x88678D0A, p)
    check("Entry with token passes, token is single-use", e.st.permit == 1 and e.rd32(p + 0x3C) == 0)
    e.call(0x88678D0A, p)
    check("replayed parameter block refused", e.st.permit == 1)
    check("ROM untouched (dialer/gate)", rom_ok(e) and not e.violations)

    # ---------------- free-text search ----------------
    def search(text):
        e = new()
        u = alloc(e, len(text) + 1, text + b"\0")
        nblk = len(e.blocks)
        e.call(NS["SearchWrap"], 0x1234, u, 7)
        (ptr, s), = e.st.access
        return e, u, ptr, s, nblk
    for raw, exp in ((b"www.ynet.co.il", None), (b"http://example.com/a b", None), (b"192.168.1.1", None),
                     (b"hello world", b"http://www.google.com/search?q=hello+world"),
                     (b"  weather  ", b"http://www.google.com/search?q=weather"),
                     (b"a&b=c?", b"http://www.google.com/search?q=a%26b%3Dc%3F"),
                     ("שלום".encode("utf-8"), b"http://www.google.com/search?q=%D7%A9%D7%9C%D7%95%D7%9D"),
                     (bytes([0xE9, 0xDC, 0xD5, 0xDD]), b"http://www.google.com/search?q=%D7%A9%D7%9C%D7%95%D7%9D"),
                     ("über".encode("latin-1"), b"http://www.google.com/search?q=%C3%BCber")):
        e, u, ptr, s, nblk = search(raw)
        if exp is None:
            check(f"search: URL kept as is: {raw!r}", ptr == u)
        else:
            check(f"search: {raw!r} -> {exp.decode()}", s == exp, s)
            check(f"search: temp buffer freed ({raw!r})", len(e.blocks) == nblk and not e.violations)
    e = new()
    big = b"x " * 300
    u = alloc(e, len(big) + 1, big + b"\0")
    e.call(NS["SearchWrap"], 0, u, 0)
    check("search: very long text passed through unchanged (no overflow)", e.st.access[0][0] == u and not e.violations)

    # ---------------- Bluetooth (v18) ----------------
    e = new()
    e.mu.mem_map(0x81710000, 0x10000)
    e.st.sco = 0
    check("BT: no SCO, no A2DP -> 0", e.call(NS["BtCheckScoOrA2dp"]) == 0)
    e.mu.mem_write(0x8171AEEC + 0x3C, struct.pack("<I", 5))
    check("BT: A2DP streaming -> 1 (no sniff mid-stream)", e.call(NS["BtCheckScoOrA2dp"]) == 1)
    e.st.sco = 1; e.mu.mem_write(0x8171AEEC + 0x3C, bytes(4))
    check("BT: SCO active -> 1 (stock behaviour kept)", e.call(NS["BtCheckScoOrA2dp"]) == 1)
    for va, new_ in ((0x88563070, "0020"), (0x885630E8, "31d0"), (0x88016A8C, "00bf"), (0x8856A870, "00bf")):
        check(f"BT data patch at {va:#x}", d[o(va):o(va) + 2].hex() == new_)
except Fault as ex:
    check("no emulator fault (net/menu)", False, ex)

# ---------------- maps chooser ----------------
def maps_sim(files, card=True):
    p = os.path.join(BUILD, "simmaps")
    shutil.rmtree(p, ignore_errors=True)
    os.makedirs(os.path.join(p, "D"))
    if card:
        os.makedirs(os.path.join(p, "E"), exist_ok=True)
    for rel, data in files.items():
        fp = os.path.join(p, *rel.split("/"))
        os.makedirs(os.path.dirname(fp), exist_ok=True)
        open(fp, "wb").write(data)
    return p


def maps_open(sim):
    e = new(sim=sim)
    e.call(MENU_HEAD | 1, 0, 0, 0xB0D00)
    e.wid = 0x00330079
    return e


def txt(e):
    return [t["text"] for t in e.texts]


try:
    real = open(REAL_MAP, "rb").read()
    e = maps_open(maps_sim({}, card=False))
    check("maps: no card -> 'לא נמצא כרטיס זיכרון'", any("כרטיס זיכרון" in t for t in txt(e)), txt(e))
    e = maps_open(maps_sim({"E/Photos/a.jpg": b"jpg", "E/notes.txt": b"x"}))
    check("maps: card without maps -> 'לא נמצאו קבצי מפה'", any("קבצי מפה" in t for t in txt(e)), txt(e))
    e = maps_open(maps_sim({"E/israel.map": real}))
    check("maps: single valid map opens directly", any("מפות ישראל" in t for t in txt(e)) and e.open_files() == 1, txt(e))
    check("maps: map drawn (header + softkeys)", any("2468" in t.replace(" ", "") for t in txt(e)), txt(e))
    e.texts = []; e.key(0x18 - 0x13)       # LSK with one file: nothing to choose
    e = maps_open(maps_sim({"E/israel.map": real, "E/maps/north.map": real, "D/bad.map": b"NOTAMAP" * 40}))
    t0 = txt(e)
    check("maps: several files -> chooser list (israel first)", any("בחירת מפה" in t for t in t0) and any("israel" in t for t in t0)
          and any("north" in t for t in t0) and any("bad" in t for t in t0), t0)
    check("maps: nothing opened while choosing", e.open_files() == 0)
    e.texts = []; e.key(0x02); e.key(0x02); e.texts = []; e.key(0x16)   # down x2 -> bad.map (D: is scanned last), OK
    check("maps: invalid file -> 'קובץ המפה פגום' and closed", any("פגום" in t for t in txt(e)) and e.open_files() == 0, txt(e))
    e.texts = []; e.key(0x16)
    check("maps: OK after error -> back to the list", any("בחירת מפה" in t for t in txt(e)), txt(e))
    e.texts = []; e.key(0x01); e.texts = []; e.key(0x16)                 # up -> north, OK
    check("maps: second valid map opens", e.open_files() == 1 and any("מפות ישראל" in t for t in txt(e)), txt(e))
    e.texts = []; e.key(0x05)
    check("maps: LSK in map -> back to chooser", any("בחירת מפה" in t for t in txt(e)), txt(e))
    e.texts = []; e.key(0x17)
    check("maps: RSK exits, file closed, no leaks", 0x00330079 not in e.wins and e.open_files() == 0 and not e.blocks, (list(e.wins), e.blocks))
    check("maps: ROM untouched", rom_ok(e) and not e.violations, e.violations[:3])
except Fault as ex:
    check("no emulator fault (maps)", False, ex)

# ---------------- PDF ----------------
def pdf_file(objs, trailer_root=1, xref=True, extra=b""):
    out = bytearray(b"%PDF-1.5\n%\xe2\xe3\xcf\xd3\n")
    offs = {}
    for num, body in objs:
        offs[num] = len(out)
        out += b"%d 0 obj\n" % num + body + b"\nendobj\n"
    out += extra
    if xref:
        x = len(out)
        n = max(offs) + 1
        out += b"xref\n0 %d\n0000000000 65535 f \n" % n
        for k in range(1, n):
            out += b"%010d 00000 n \n" % offs.get(k, 0)
        out += b"trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (n, trailer_root, x)
    return bytes(out)


def stream(data, flate=False, extra=b""):
    if flate:
        data = zlib.compress(data)
        return b"<< /Length %d /Filter /FlateDecode %s>>\nstream\n" % (len(data), extra) + data + b"\nendstream"
    return b"<< /Length %d %s>>\nstream\n" % (len(data), extra) + data + b"\nendstream"


def make_pdfs(dirp):
    os.makedirs(dirp, exist_ok=True)
    # A: two pages, Helvetica, inherited resources, indirect /Length, paragraphs
    c1 = b"BT /F1 12 Tf 72 720 Td (Hello PDF world) Tj 0 -14 Td (second line) Tj 0 -40 Td [(New) -300 (para)] TJ ET"
    c2 = b"BT /F1 12 Tf 1 0 0 1 72 700 Tm (Page two \\(2\\)) Tj ET"
    A = pdf_file([
        (1, b"<< /Type /Catalog /Pages 2 0 R >>"),
        (2, b"<< /Type /Pages /Kids [3 0 R 6 0 R] /Count 2 /Resources << /Font << /F1 4 0 R >> >> >>"),
        (3, b"<< /Type /Page /Parent 2 0 R /Contents 5 0 R >>"),
        (4, b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"),
        (5, b"<< /Length 9 0 R >>\nstream\n" + c1 + b"\nendstream"),
        (6, b"<< /Type /Page /Parent 2 0 R /Contents [7 0 R] >>"),
        (7, stream(c2, flate=True)),
        (9, b"%d" % len(c1)),
    ])
    open(os.path.join(dirp, "a_simple.pdf"), "wb").write(A)
    # B: PDF 1.5 object stream + Type0 font + ToUnicode (bfchar + bfrange), Flate, xref stream only
    cmap = (b"/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
            b"6 beginbfchar\n<0001> <05E9>\n<0002> <05DC>\n<0003> <05D5>\n<0004> <05DD>\n<0005> <0020>\n<0006> <05E2>\nendbfchar\n"
            b"1 beginbfrange\n<0010> <0012> <0041>\nendbfrange\nendcmap CMapName currentdict /CMap defineresource pop end end")
    cont = b"BT /F7 11 Tf 300 700 Td <000100020003000400050006000300020004> Tj 0 -13 Td <001000110012> Tj ET"
    inner = [(1, b"<< /Type /Catalog /Pages 2 0 R >>"), (2, b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"),
             (3, b"<< /Type /Page /Parent 2 0 R /Resources << /Font << /F7 4 0 R >> >> /Contents 6 0 R >>"),
             (4, b"<< /Type /Font /Subtype /Type0 /BaseFont /Arial /Encoding /Identity-H /ToUnicode 5 0 R >>")]
    hdr, body = b"", b""
    for num, ob in inner:
        hdr += b"%d %d " % (num, len(body)); body += ob + b" "
    stm = zlib.compress(hdr + body)
    B = pdf_file([
        (5, stream(cmap, flate=True)),
        (6, stream(cont, flate=True)),
        (7, b"<< /Type /ObjStm /N 4 /First %d /Filter /FlateDecode /Length %d >>\nstream\n" % (len(hdr), len(stm)) + stm + b"\nendstream"),
        (8, b"<< /Type /XRef /Size 9 /Root 1 0 R /W [1 4 2] /Length 0 >>\nstream\n\nendstream"),
    ], xref=False, extra=b"startxref\n0\n%%EOF\n")
    open(os.path.join(dirp, "b_objstm.pdf"), "wb").write(B)
    # C: Hebrew in visual order through /Differences (afii names), "123" must stay LTR
    diffs = b"[224 " + b" ".join(b"/afii%d" % (57664 + k) for k in range(27)) + b"]"
    vis = bytes([ord("1"), ord("2"), ord("3"), 32, 0xED, 0xE5, 0xEC, 0xF9])       # "123 םולש"
    C = pdf_file([
        (1, b"<< /Type /Catalog /Pages 2 0 R >>"), (2, b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"),
        (3, b"<< /Type /Page /Parent 2 0 R /Resources << /Font << /H 4 0 R >> >> /Contents 5 0 R >>"),
        (4, b"<< /Type /Font /Subtype /TrueType /BaseFont /David /Encoding << /Differences " + diffs + b" >> >>"),
        (5, stream(b"BT /H 12 Tf 72 700 Td (" + vis + b") Tj ET")),
    ])
    open(os.path.join(dirp, "c_visual.pdf"), "wb").write(C)
    # D: damaged files
    open(os.path.join(dirp, "d_garbage.pdf"), "wb").write(b"%PDF-1.4\n" + os.urandom(3000))
    open(os.path.join(dirp, "d_trunc.pdf"), "wb").write(A[:len(A) * 2 // 3])
    open(os.path.join(dirp, "d_notpdf.pdf"), "wb").write(b"hello, this is text" * 10)
    # E: 600 pages (capped), F: image-only page, G: unsupported filter
    objs = [(1, b"<< /Type /Catalog /Pages 2 0 R >>"), (3, b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")]
    kids = []
    for k in range(600):
        pn, cn = 10 + 2 * k, 11 + 2 * k
        kids.append(b"%d 0 R" % pn)
        objs.append((pn, b"<< /Type /Page /Parent 2 0 R /Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >>" % cn))
        objs.append((cn, stream(b"BT /F1 12 Tf 72 700 Td (page %d) Tj ET" % (k + 1))))
    objs.append((2, b"<< /Type /Pages /Kids [" + b" ".join(kids) + b"] /Count 600 >>"))
    open(os.path.join(dirp, "e_600.pdf"), "wb").write(pdf_file(sorted(objs)))
    F = pdf_file([(1, b"<< /Type /Catalog /Pages 2 0 R >>"), (2, b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"),
                  (3, b"<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>"),
                  (4, stream(b"q 100 0 0 100 0 0 cm /Im1 Do Q"))])
    open(os.path.join(dirp, "f_image.pdf"), "wb").write(F)
    G = pdf_file([(1, b"<< /Type /Catalog /Pages 2 0 R >>"), (2, b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"),
                  (3, b"<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>"),
                  (4, b"<< /Length 10 /Filter /LZWDecode >>\nstream\n0123456789\nendstream")])
    open(os.path.join(dirp, "g_lzw.pdf"), "wb").write(G)


BOOK = 160          # sizeof(epub_book_t) is 144; keep slack
OFF_CNT, OFF_CAP, OFF_CLEAN, OFF_LEN, OFF_TITLE = 108, 118, 120, 124, 8


def pdf_run(name, pages=(0,)):
    e = new(sim=PSIM)
    bk = alloc(e, BOOK)
    wp = alloc(e, 128, ("E:\\pdf\\" + name).encode("utf-16le") + b"\0\0")
    rc = e.call(ES["epub_open"], bk, wp, 0, 0)
    rc = rc - (1 << 32) if rc & 0x80000000 else rc
    res = {"rc": rc, "count": 0, "text": [], "title": None}
    if rc == 0:
        res["count"] = struct.unpack("<H", e.mu.mem_read(bk + OFF_CNT, 2))[0]
        res["title"] = cstr(e, bk + OFF_TITLE).decode("utf-8", "replace")
        for pg in pages:
            r2 = e.call(ES["epub_load_chapter"], bk, pg)
            p = e.rd32(bk + OFF_CLEAN); n = e.rd32(bk + OFF_LEN)
            res["text"].append((r2, bytes(e.mu.mem_read(p, n)).decode("utf-8", "replace") if p else None))
        e.call(ES["epub_close"], bk)
    res["leak"] = len(e.blocks) - 2          # bk + wp remain
    res["files"] = e.open_files()
    res["viol"] = e.violations[:3]
    res["peak"] = e.peak_heap
    res["rom"] = rom_ok(e)
    return res


PSIM = os.path.join(BUILD, "simpdf")
shutil.rmtree(PSIM, ignore_errors=True)
os.makedirs(os.path.join(PSIM, "D"))
make_pdfs(os.path.join(PSIM, "E", "pdf"))
try:
    r = pdf_run("a_simple.pdf", (0, 1))
    check("pdf A: opens, 2 pages, title from file name", r["rc"] == 0 and r["count"] == 2 and r["title"] == "a_simple", r)
    check("pdf A p1: lines joined, paragraph kept", r["text"] and r["text"][0][1] == "Hello PDF world second line\nNew para", r["text"][:1])
    check("pdf A p2: Flate content, Tm, escaped parens", len(r["text"]) > 1 and r["text"][1][1] == "Page two (2)", r["text"][1:])
    check("pdf A: no leaks, files closed, no heap violation", r["leak"] == 0 and r["files"] == 0 and not r["viol"], r)
    r = pdf_run("b_objstm.pdf")
    check("pdf B: ObjStm pages + Type0 ToUnicode (Hebrew + bfrange)", r["rc"] == 0 and r["count"] == 1 and r["text"][0][1] == "שלום עולם ABC", r)
    check("pdf B: clean", r["leak"] == 0 and r["files"] == 0 and not r["viol"], r)
    r = pdf_run("c_visual.pdf")
    check("pdf C: visual-order Hebrew reversed to logical, digits kept", r["rc"] == 0 and r["text"][0][1] == "שלום 123", r)
    for nm, want in (("d_garbage.pdf", (-2, -3)), ("d_notpdf.pdf", (-2,)), ("d_trunc.pdf", (0, -3))):
        r = pdf_run(nm)
        check(f"pdf damaged {nm}: clean error/partial, no crash, no leak", r["rc"] in want and r["leak"] == 0 and r["files"] == 0 and not r["viol"] and r["rom"], r)
    r = pdf_run("e_600.pdf", (0, 399))
    check("pdf E: 600 pages capped at 400, order kept", r["rc"] == 0 and r["count"] == 400 and r["text"][0][1] == "page 1" and r["text"][1][1] == "page 400", (r["rc"], r["count"], r["text"]))
    check("pdf E: heap peak bounded (< 1.5 MB)", r["peak"] < 1536 * 1024, r["peak"])
    r = pdf_run("f_image.pdf")
    check("pdf F: image-only page shows '—'", r["rc"] == 0 and r["text"][0][1] == "\u2014", r)
    r = pdf_run("g_lzw.pdf")
    check("pdf G: unsupported filter -> '—', no crash", r["rc"] == 0 and r["text"][0][1] == "\u2014" and not r["viol"], r)
    r = pdf_run("missing.pdf")
    check("pdf: missing file -> EPUB_ERR_OPEN", r["rc"] == -1 and r["leak"] == 0, r)

    # UI: the reader lists PDFs and opens one
    e = new(sim=PSIM)
    e.call(MENU_HEAD | 1, 0, 0, 0xB0B00)
    e.wid = 0x00330077
    def step(k):
        e.texts = []; e.key(k); return txt(e)
    step(0x16)                 # home: "open book"
    step(0x16)                 # drives: E:
    step(0x02); t1 = step(0x16)  # E:\ -> ".." , "pdf"
    check("UI: file browser lists PDF files", any("a_simple" in t for t in t1) and any("PDF" in t for t in t1), t1)
    step(0x02); step(0x16)     # first file in the folder: a_simple.pdf
    check("UI: PDF opens in the reader and shows its text", any("Hello PDF world" in t for t in txt(e)), txt(e)[:12])
    e.texts = []; e.key(0x0A)          # 3: next chapter = next page
    check("UI: next page key shows PDF page 2", any("Page two" in t for t in txt(e)), txt(e)[:12])
    check("UI: no heap/ROM violations", not e.violations and rom_ok(e), e.violations[:3])
except Fault as ex:
    check("no emulator fault (pdf)", False, ex)

print("RESULT:", "OK" if not fails else "FAILED (%d): %s" % (len(fails), ", ".join(fails)))
