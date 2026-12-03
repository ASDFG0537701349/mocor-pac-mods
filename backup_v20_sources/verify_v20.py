"""Verify the v20 PAC: static layout + emulator integration tests through the real hook chains."""
import hashlib, os, struct, sys
sys.stdout.reconfigure(encoding="utf-8")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "firmware_notes_epub_v2", "emu2"))
from emu import Emu, Fault

DL = os.path.join(os.path.expanduser("~"), "Downloads")
PAC = os.path.join(DL, "TEST_6_holybooks_plus_epub_v20_browser_data.pac")
BASE = os.path.join(DL, "backup_before_v20", "TEST_6_holybooks_plus_epub_v17_maps_tools.pac")
SIM = os.path.join(HERE, "firmware_notes_epub_v2", "emu2", "simT")
U0, VA0 = 966872, 0x88000000
fails = []


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)))
    if not cond:
        fails.append(name)


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc


d = open(PAC, "rb").read()
b = open(BASE, "rb").read()
o = lambda va: U0 + va - VA0
u32 = lambda buf, va: struct.unpack_from("<I", buf, o(va))[0]

# ---------------- static ----------------
c1, c2 = struct.unpack_from("<HH", d, 2120)
check("CRC1", c1 == crc16(d[:2120]))
check("CRC2", c2 == crc16(d[2124:]))
check("same size as base", len(d) == len(b))

ALLOWED = [(0x88EDC000, 0x88EDD000), (0x88EDD000, 0x88EE0000),
           (0x88D87BF0 + 12 * 40, 0x88D87BF0 + 12 * 40 + 4), (0x88D87BF0 + 13 * 40, 0x88D87BF0 + 13 * 40 + 4),
           (0x88F0C700, 0x88F0C700 + 15 * 40), (0x88140490, 0x88140494)]
runs, i = [], 0
while i < len(d):
    if d[i] != b[i]:
        j = i
        while j < len(d) and d[j] != b[j]:
            j += 1
        runs.append((i, j)); i = j
    else:
        i += 1
outside = []
for s, e in runs:
    if s < 2124 and e <= 2124 and s >= 2120:
        continue                                   # CRC field
    va_s, va_e = VA0 + s - U0, VA0 + e - U0
    if not any(a <= va_s and va_e <= z for a, z in ALLOWED):
        outside.append((hex(s), hex(e)))
check("only expected byte ranges changed", not outside, outside[:5])
print("   changed runs:", len(runs))

settings = [u32(d, 0x88F0C700 + k * 40) for k in range(12)]
check("settings count 12", u32(d, 0x88140490) == 12, u32(d, 0x88140490))
check("settings order", settings == [0x1B, 0x1A, 0x6B, 0x1D, 0x1E, 0xB0F20, 0x20, 0x21, 0xB0500, 0xC0043, 0xB0880, 0xB0F00],
      [hex(x) for x in settings])
check("settings data label", u32(d, 0x88F0C700 + 5 * 40 + 0x14) == 0x4000F006)
check("settings data softkeys = Connections'", d[o(0x88F0C700 + 5 * 40 + 8):o(0x88F0C700 + 5 * 40 + 0x14)]
      == d[o(0x88F0C700 + 4 * 40 + 8):o(0x88F0C700 + 4 * 40 + 0x14)])
check("settings rows 12-14 empty", not any(d[o(0x88F0C700 + 12 * 40):o(0x88F0C700 + 15 * 40)]))
check("main slot 12 = Tools 0xB0F80", u32(d, 0x88D87BF0 + 12 * 40) == 0xB0F80)
check("main slot 13 = Browser 0xB0F60", u32(d, 0x88D87BF0 + 13 * 40) == 0xB0F60)
check("main menu count unchanged (14)", u32(d, 0x881404AC) == 14)
check("hook heads unchanged", u32(d, 0x88E6811C) == 0x88EDD001 and u32(d, 0x88EF40C4) == 0x88EDD021)

# ---------------- emulator ----------------
class State:
    pass


def new(lang=18, gprs=0, stub_prev=True):
    e = Emu(PAC, SIM, fast=True)
    e.rom0 = bytes(e.mu.mem_read(0x88000000, 0x1000000))
    st = State(); st.gprs = gprs; st.sets = []; st.entry = []; st.passed = []; st.lpassed = []
    e.add_stub(0x88B2EAE6, lambda: e.ret(st.gprs))
    def s_set():
        v = e.r(0); st.sets.append(v); st.gprs = v; e.ret(1)
    e.add_stub(0x88B2ED04, s_set)
    def s_entry():
        p = e.r(0); st.entry.append(bytes(e.mu.mem_read(p, 64))); e.ret(0)
    e.add_stub(0x88678D0A, s_entry)
    e.add_stub(0x88365208, lambda: e.ret(0x00777777))
    e.add_stub(0x883665BE, lambda: e.ret(lang))
    def s_prev_menu():
        st.passed.append(e.r(2)); e.ret(0)
    if stub_prev:
        e.add_stub(0x88EDA000, s_prev_menu)      # Maps = next hook after netapps
    def s_prev_label():
        st.lpassed.append(e.r(0)); e.ret(0)
    e.add_stub(0x88EDA020, s_prev_label)
    e.st = st
    return e


def label(e, tid, head=0x88EF4098):
    buf = 0x66000800
    e.mu.mem_write(buf, bytes(8))
    r = e.call(head | 1, tid, buf)
    ptr, ln = e.rd32(buf), struct.unpack("<H", e.mu.mem_read(buf + 4, 2))[0]
    s = "".join(chr(struct.unpack("<H", e.mu.mem_read(ptr + 2 * k, 2))[0]) for k in range(ln)) if ptr else None
    return r, s


MENU_HEAD = 0x88EBEC48     # real chain start: dispatcher 0x88337BC8 does b.w here
try:
    # data toggle through the full chain
    e = new(gprs=0)
    r = e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("data item handled", r == 1, r)
    check("ON -> Set(1) (OFF)", e.st.sets == [1], e.st.sets)
    check("repaint posted to focus win", (0x00777777, 0xF024) in e.posted, e.posted)
    r = e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("OFF -> Set(0) (ON)", e.st.sets == [1, 0], e.st.sets)
    e.st.gprs = 2                               # unexpected NV value counts as OFF (as the firmware does)
    e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("nonzero NV -> turn ON", e.st.sets[-1] == 0, e.st.sets)
    # (emu.check_rom() hashes 16,773,120 B but reads 16 MiB back, so it can never pass: compare snapshots)
    check("no heap violations, ROM untouched (toggle)",
          not e.violations and bytes(e.mu.mem_read(0x88000000, 0x1000000)) == e.rom0, e.violations[:3])

    # labels, through the patched getter's hook head
    e = new(lang=18, gprs=0)
    check("HE label ON", label(e, 0x4000F006)[1] == "נתונים ניידים: פועל", label(e, 0x4000F006))
    e.st.gprs = 1
    check("HE label OFF", label(e, 0x4000F006)[1] == "נתונים ניידים: כבוי", label(e, 0x4000F006))
    e.call(MENU_HEAD | 1, 0, 0, 0xB0F20)
    check("label follows toggle", label(e, 0x4000F006)[1] == "נתונים ניידים: פועל")
    e.st.gprs = 1                               # changed elsewhere in the system
    check("label follows external change", label(e, 0x4000F006)[1] == "נתונים ניידים: כבוי")
    e2 = new(lang=0, gprs=0)
    check("EN label ON", label(e2, 0x4000F006)[1] == "Mobile data: On", label(e2, 0x4000F006))
    e2.st.gprs = 1
    check("EN label OFF", label(e2, 0x4000F006)[1] == "Mobile data: Off")
    check("browser label", label(e, 0x4000F004)[1] == "דפדפן", label(e, 0x4000F004))
    check("tools label", label(e, 0x4000F005)[1] == "כלים", label(e, 0x4000F005))
    label(e, 0x4000F003)
    check("maps label passed down the chain", 0x4000F003 in e.st.lpassed, e.st.lpassed)
    label(e, 0x40000DF4)
    check("stock label passed down the chain", 0x40000DF4 in e.st.lpassed, e.st.lpassed)

    # native browser
    e = new()
    r = e.call(MENU_HEAD | 1, 0, 0, 0xB0F60)
    check("browser item handled", r == 1, r)
    check("native Dorado Entry called once", len(e.st.entry) == 1, len(e.st.entry))
    check("Entry param: type 0, zeroed", e.st.entry and e.st.entry[0] == bytes(64), e.st.entry[:1])

    # pass-through of ids that belong to others
    for mid, what in ((0xB0F00, "Settings>About"), (0xB0E00, "Vaada network search"), (0xB0D00, "Maps")):
        e = new()
        e.call(0x88EDD001, 0, 0, mid)
        check(f"{what} ({mid:#x}) not intercepted", mid in e.st.passed and not e.wins and not e.st.entry
              and not e.st.sets, (e.st.passed, list(e.wins)))

    # Tools window -> browser row -> native browser; EPUB row still works
    e = new()
    e.call(MENU_HEAD | 1, 0, 0, 0xB0F80)
    check("Tools opens from 0xB0F80", 0x0033007B in e.wins, [hex(w) for w in e.wins])
    e.wid = 0x0033007B
    e.key(0x0F); e.key(0x0C)
    check("Tools > browser -> native Entry", len(e.st.entry) == 1, len(e.st.entry))
    check("Tools closed", 0x0033007B not in e.wins)
    e = new(stub_prev=False)
    e.call(MENU_HEAD | 1, 0, 0, 0xB0F80); e.wid = 0x0033007B; e.key(0x0C)
    check("Tools > EPUB still opens", 0x00330077 in e.wins, [hex(w) for w in e.wins])

    # regressions: other mod apps still reachable through the chain
    e = new(stub_prev=False); e.call(MENU_HEAD | 1, 0, 0, 0xB0C00)
    check("Games still opens", 0x00330078 in e.wins, [hex(w) for w in e.wins])
    e = new(stub_prev=False); e.call(MENU_HEAD | 1, 0, 0, 0xB0D00)
    check("Maps still opens", 0x00330079 in e.wins, [hex(w) for w in e.wins])
    check("ROM untouched after all app runs", bytes(e.mu.mem_read(0x88000000, 0x1000000)) == e.rom0)
except Fault as ex:
    check("no emulator fault", False, ex)

print("RESULT:", "OK" if not fails else "FAILED: " + ", ".join(fails))
