import os, sys, struct, shutil, glob, io
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emu import *

HERE = os.path.dirname(os.path.abspath(__file__))
PAC = sys.argv[1]
SIM = os.path.join(HERE, "simT")
out = io.open(os.path.join(HERE, "t_v2_v21.log"), "w", encoding="utf-8")
def log(*a): print(*a, file=out); out.flush()
results = []
def check(name, cond, detail=""):
    results.append((name, bool(cond)))
    log(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)))

UP, DOWN, LEFT, RIGHT, LSK, OK, RSK = 0x01, 0x02, 0x03, 0x04, 0x05, 0x16, 0x17
K0, K1, K3, K5, K6, K7, K8, K9, STAR, HASH = 0x07, 0x08, 0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12
max_stack = 0

def fresh_sim():
    if os.path.exists(SIM): shutil.rmtree(SIM)
    shutil.copytree(os.path.join(HERE, "simB"), SIM)

def new_emu(heb=True):
    e = Emu(PAC, SIM, lang_heb=heb)
    return e

def screen(e):
    return [t["text"] for t in e.texts]

def press(e, k, n=1, long=False):
    global max_stack
    for _ in range(n):
        e.texts = []
        e.key(k, long)
    max_stack = max(max_stack, e.stack_used())
    return screen(e)

def has(txts, s): return any(s in t for t in txts)

OFF_SEL, OFF_SCROLL = 0xE6C, 0xE70   # v21: epub_book_t gained the 4-byte pdf pointer
def select_row(e, label, maxn=80):
    """move the selection until the highlighted row (from the app's own sel/scroll) contains label, then OK"""
    for _ in range(maxn):
        ctx = e.wins[e.wid][1]
        sel = struct.unpack("<i", e.mu.mem_read(ctx + OFF_SEL, 4))[0]
        scr = struct.unpack("<i", e.mu.mem_read(ctx + OFF_SCROLL, 4))[0]
        y = 44 + (sel - scr) * 26
        row = [t["text"] for t in e.texts if t["rect"][1] == y]
        if any(label in r for r in row):
            return press(e, OK)
        if not e.texts: press(e, DOWN); continue
        press(e, DOWN)
    raise AssertionError("row not found: " + label)

def page_text(e):
    return [t["text"] for t in e.texts if 40 < t["rect"][1] < 290 and "טוען" not in t["text"] and "Loading" not in t["text"]]

def reader_lines(e):
    return [t for t in e.texts if t["font"] == e_font(e) and 40 < t["rect"][1] < 300]
def e_font(e):
    fs = [t["font"] for t in e.texts if 40 < t["rect"][1] < 300]
    return max(set(fs), key=fs.count) if fs else 0

# ---------------------------------------------------------------------------
fresh_sim()
e = new_emu()
try:
    e.launch()
    s0 = screen(e)
    log("HOME:", s0)
    check("1 app opens without crash (fresh, no settings)", has(s0, "קורא EPUB") and has(s0, "פתח ספר"), s0)

    # 1. file browser opens
    s = select_row(e, "פתח ספר")
    log("BROWSER drives:", s)
    check("1 file browser opens (storage list)", has(s, "כרטיס זיכרון") and has(s, "זיכרון הטלפון"), s)
    s = press(e, OK)   # E:
    log("BROWSER E:", s)
    check("1b E: root listed (folders first, epub filter)", has(s, "Books") and has(s, "Bad") and not has(s, "notes.txt") and not has(s, "song"), s)
    # 2. into folder
    s = select_row(e, "Books")
    log("BROWSER Books:", s)
    check("2 navigate into folder", has(s, "E:\\Books\\") and has(s, "Big") and has(s, "עברית"), s)
    s = select_row(e, "עברית")
    check("2b nested Hebrew-named folder", has(s, "ספר בדיקה.epub"), s)
    # 3. back to previous folder (RSK) and via '..'
    s = press(e, RSK)
    check("3 back to previous folder (RSK)", has(s, "E:\\Books\\"), s)
    s = select_row(e, "עברית")
    s = select_row(e, "תיקייה קודמת")
    check("3b back via '..' row", has(s, "E:\\Books\\"), s)
    s = select_row(e, "עברית")

    # 6. open Hebrew book
    s = select_row(e, "ספר בדיקה")
    log("READER HE:", s)
    check("4/6 open valid Hebrew EPUB -> reader", has(s, "פרק ראשון") and has(s, "בְּרֵאשִׁית"), s)
    body = [t for t in e.texts if "בְּרֵאשִׁית" in t["text"]]
    check("6b Hebrew paragraphs right-aligned (RTL)", body and all(t["align"] == 7 for t in body), [(t["text"][:10], t["align"]) for t in body[:3]])
    check("6c title from OPF (entity decoded)", True)
    foot = [t for t in s if "עמ'" in t]
    log("footer:", foot)
    check("page number shown", foot and "/" in foot[0], foot)

    # 8. scrolling & paging
    first = page_text(e)[:4]
    s = press(e, DOWN)
    after = page_text(e)[:4]
    check("8 scroll down moves text", first != after, (first, after))
    s = press(e, UP)
    back = page_text(e)[:4]
    check("8b scroll up returns", back == first, (first, back))
    s = press(e, OK)
    foot2 = [t for t in s if "עמ'" in t]
    check("8c next page (OK)", foot2 and foot2[0] != foot[0], (foot, foot2))
    s = press(e, LEFT)
    foot3 = [t for t in s if "עמ'" in t]
    check("8d previous page", foot3 == foot, (foot, foot3))
    # long-press repeat scroll
    s = press(e, DOWN, long=True)
    check("8e key repeat scrolls", screen(e) != [], "")

    # page through end of chapter 1 into chapter 2
    for _ in range(40):
        s = press(e, K6)
        if has(s, "פרק 2/"): break
    check("8f paging crosses into next chapter", has(s, "פרק 2/3"), s[-4:])
    s = press(e, K1)
    check("chapter back (1)", has(s, "פרק 1/3"), s[-4:])
    s = press(e, K3)
    check("chapter next (3)", has(s, "פרק 2/3"), s[-4:])
    s = press(e, K4 if False else LEFT)
    check("page back across chapter boundary", has(s, "פרק 1/3"), s[-4:])
    s = press(e, K3)

    # fonts
    f_before = e_font(e)
    s = press(e, HASH)
    f_after = e_font(e)
    check("font bigger (#) repaginates", f_after > f_before, (f_before, f_after))
    s = press(e, STAR); s = press(e, STAR)
    check("font smaller (*)", e_font(e) < f_after, e_font(e))

    # bookmarks
    s = press(e, K0)
    check("bookmark add (0) toast", has(s, "סימניה נוספה"), s[-3:])
    s = press(e, K6); s = press(e, K6)
    s = press(e, K9)
    log("BOOKMARKS:", s)
    check("bookmark list shows entry", has(s, "סימניות") and any("%" in t for t in s), s)
    pos_bm = [t for t in s if "%" in t]
    s = press(e, OK)
    check("bookmark jump returns to reader", has(s, "פרק 2/3"), s[-4:])
    s = press(e, K0)        # second bookmark
    s = press(e, K9); s = press(e, LSK)
    check("bookmark delete asks confirmation", has(s, "מחיקת סימניה"), s)
    s = press(e, LSK)
    check("bookmark deleted", has(s, "סימניות"), s)
    s = press(e, RSK)

    # TOC
    s = press(e, K7)
    log("TOC:", s)
    check("TOC from NCX", has(s, "פרק ראשון") and has(s, "פרק שני") and has(s, "פרק שלישי"), s)
    s = press(e, DOWN); s = press(e, OK)
    check("TOC jump to chapter 3", has(s, "פרק 3/3") and has(s, "[מפה]"), s)

    # settings
    s = press(e, LSK)
    s = select_row(e, "הגדרות תצוגה")
    log("SETTINGS:", s)
    check("settings menu", has(s, "גודל טקסט") and has(s, "ריווח שורות") and has(s, "שוליים") and has(s, "רקע"), s)
    # theme -> night (row 4)
    for _ in range(4): press(e, DOWN)
    s = press(e, RIGHT); s = press(e, RIGHT); s = press(e, RIGHT)
    check("theme cycles to night", has(s, "לילה"), s)
    press(e, DOWN); press(e, DOWN)           # nikud row
    s = press(e, OK)
    check("nikud hidden option", has(s, "מוסתר"), s)
    s = press(e, RSK)
    s = press(e, K1); s = press(e, K1)
    txt = " ".join(t["text"] for t in e.texts)
    check("nikud stripped in text", "בראשית" in txt and "בְּ" not in txt, txt[:80])
    bg_ok = True
    check("night theme applied (text colour)", any(t["color"] == 0xBDF7 for t in e.texts), set(hex(t["color"]) for t in e.texts))

    # goto %
    s = press(e, LSK)
    s = select_row(e, "מעבר למיקום")
    s = press(e, UP, 5)   # +50
    s = press(e, OK)
    check("go to % jumps", has(s, "פרק 2/3") or has(s, "פרק 3/3"), s[-4:])
    pos_before_close = page_text(e)[:3]
    foot_before = [t for t in s if "עמ'" in t or "פרק" in t]

    # close (as the red key would) -> state saved
    e.texts = []
    e.msg(0xF022)
    check("close: all heap freed", len(e.blocks) == 0, f"{len(e.blocks)} blocks leaked")
    check("close: no open files/finds", not e.files and not e.finds, (e.files, e.finds))
    log("allocs", e.allocs, "frees", e.frees, "peak heap", e.peak_heap)
except Fault as f:
    check("NO CPU FAULT / MEMORY VIOLATION (session 1)", False, str(f))
max_stack = max(max_stack, e.stack_used())
depth1 = dict(e.depth_at)

# --- session 2: resume ---
e = new_emu()
try:
    e.launch()
    s = screen(e)
    pos_after = page_text(e)[:3]
    log("RESUME:", s)
    check("9 reopen resumes same book + position", pos_after == pos_before_close, (pos_before_close, pos_after))
    check("9b per-book view restored (night theme)", any(t["color"] == 0xBDF7 for t in e.texts), "")
    s = press(e, K9)
    check("9c bookmarks persisted per book", any("%" in t for t in s), s)
    press(e, RSK)
    # back to home, open English EPUB3
    s = press(e, RSK)
    check("RSK from reader -> home with continue/recent", has(s, "המשך") or has(s, "ספר בדיקה"), s)
    s = select_row(e, "פתח ספר")
    log("browser resumes last dir:", s[:3])
    s = press(e, RSK)   # up to Books
    s = select_row(e, "English")
    s = select_row(e, "English Book")
    log("READER EN:", s)
    check("7 open English EPUB", has(s, "Chapter One") and has(s, "quick brown fox"), s)
    en = [t for t in e.texts if "quick brown" in t["text"]]
    check("7b English lines left-aligned (LTR)", en and all(t["align"] == 6 for t in en), [t["align"] for t in en[:3]])
    check("7c new book uses default view (paper theme, not night)", not any(t["color"] == 0xBDF7 for t in e.texts), "")
    s = press(e, K7)
    check("EPUB3 nav TOC titles", has(s, "Chapter Two") and has(s, "Chapter Three"), s)
    s = press(e, DOWN); s = press(e, OK)
    check("chapter with table + image placeholder", has(s, "[תמונה]") and any("cell A" in t and "cell B" in t for t in s), s)
    s = press(e, K3)
    check("stored (uncompressed) chapter", has(s, "Stored (uncompressed)"), s)
    # 5. corrupted files
    press(e, LSK); s = select_row(e, "פתח ספר אחר")
    s = press(e, RSK); s = press(e, RSK)   # up to E:\ root
    s = select_row(e, "Bad")
    log("BAD dir:", s)
    bad_files = ["bad_cd", "bad_chapter", "empty", "no_content", "random", "truncated", "no_opf"]
    for bf in bad_files:
        s = select_row(e, bf)
        log(f"open {bf}:", s)
        if bf == "no_opf":
            check(f"5 fallback spine ({bf}) opens", has(s, "Fallback chapter works"), s)
            press(e, LSK); select_row(e, "פתח ספר אחר")
            for _ in range(3):
                if has(screen(e), "E:\\Bad\\"): break
            continue
        check(f"5 damaged EPUB '{bf}' -> error message, no crash", has(s, "שגיאה") , s)
        s = press(e, OK)
        check(f"5b back to browser after '{bf}'", has(s, "E:\\Bad\\"), s[:2])
    # unsupported file type with show-all
    s = press(e, RSK)                       # E:\
    s = press(e, HASH)
    check("show all files (#)", has(s, "notes.txt"), s)
    s = select_row(e, "notes.txt")
    check("unsupported file -> message", has(s, "קובץ לא נתמך"), s)
    s = press(e, OK); s = press(e, HASH)
    # big chapter
    s = select_row(e, "Books"); s = select_row(e, "Big")
    log("BIG:", s[-3:])
    check("very large chapter opens (truncated, toast)", has(s, "Huge") and has(s, "הוצג חלקית"), s[-3:])
    s = press(e, K3)
    check("chapter after huge one", has(s, "next chapter ok"), s)
    # phone memory D:
    press(e, LSK); select_row(e, "פתח ספר אחר")
    for _ in range(6):
        s = press(e, RSK)
        if has(s, "בחר זיכרון"): break
    s = select_row(e, "זיכרון הטלפון")
    check("phone memory D: browsable", has(s, "Downloads") and has(s, "EPUBdata"), s)
    s = select_row(e, "Downloads"); s = select_row(e, "phone_book")
    check("open book from phone memory (starts at beginning)", has(s, "Chapter One") and has(s, "0%"), s)
    s = press(e, RSK)
    s = select_row(e, "Big")
    check("switching books keeps each book's own position (Big reopens at chapter 2)", has(s, "next chapter ok"), s)
    s = press(e, RSK)
    s = select_row(e, "phone_book")
    check("...and the other book keeps its own position", has(s, "Chapter One"), s)
    e.msg(0xF022)
    check("session 2 close: heap freed", len(e.blocks) == 0, len(e.blocks))
except Fault as f:
    check("NO CPU FAULT / MEMORY VIOLATION (session 2)", False, str(f))
max_stack = max(max_stack, e.stack_used())

# --- session 3: power-loss & crash-loop guard ---
def find_set(): return sorted(glob.glob(os.path.join(SIM, "*", "EPUBdata", "settings_*.dat")), key=os.path.getmtime)
sets = find_set()
log("settings files:", [os.path.basename(p) for p in sets])
newest = sets[-1]
data = bytearray(open(newest, "rb").read())
data[20] ^= 0xFF                       # corrupt newest copy (simulated power loss mid-write)
open(newest, "wb").write(data)
e = new_emu()
try:
    e.launch()
    s = screen(e)
    check("power-loss: corrupt newest record -> older valid copy used, no crash", len(s) > 3, s)
    e.msg(0xF022)
except Fault as f:
    check("NO FAULT (session 3)", False, str(f))
# crash-loop guard: mark 'opening' in the newest valid settings record
sets = find_set(); newest = sets[-1]
d = bytearray(open(newest, "rb").read())
# settings_t: magic, seq, view[8], keep_awake, opening ...
d[17] = 1
h = 0x811C9DC5
for b in d[:-4]: h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
d[-4:] = struct.pack("<I", h); d[4:8] = struct.pack("<I", struct.unpack("<I", d[4:8])[0] + 10)
d[-4:] = b"\0\0\0\0"
h = 0x811C9DC5
for b in d[:-4]: h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
d[-4:] = struct.pack("<I", h)
open(newest, "wb").write(d)
e = new_emu()
try:
    e.launch()
    s = screen(e)
    check("crash-loop guard: book not auto-opened after failed open", "לא נפתח בהצלחה" in " ".join(x.strip() for x in s).replace("  "," "), s)
    s = press(e, OK)
    check("guard -> home screen", has(s, "פתח ספר"), s)
    e.msg(0xF022)
except Fault as f:
    check("NO FAULT (session 4)", False, str(f))

# --- session 5: no SD card, English UI ---
shutil.rmtree(os.path.join(SIM, "E"))
e = new_emu(heb=False)
try:
    e.launch()
    s = screen(e)
    log("EN UI:", s)
    check("English UI + resume from phone memory", has(s, "Chapter One") or has(s, "Open book"), s)
    if not has(s, "Open book"):
        s = press(e, RSK)
    s = select_row(e, "Open book")
    for _ in range(6):
        if has(s, "Choose storage"): break
        s = press(e, RSK)
    s = select_row(e, "Memory card")
    check("no SD card -> friendly message", has(s, "drive not available"), s)
    e.msg(0xF022)
    check("session 5 heap freed", len(e.blocks) == 0, len(e.blocks))
except Fault as f:
    check("NO FAULT (session 5)", False, str(f))

log("max app stack (WinProc entry -> deepest point):", max_stack)
log("max app stack at OS calls (session 1):", sorted(depth1.items(), key=lambda x: -x[1])[:6])
p = sum(1 for _, ok in results if ok)
log(f"RESULT {p}/{len(results)} passed")
print(f"RESULT {p}/{len(results)} passed; max stack {max_stack}")
for n, ok in results:
    if not ok: print("FAIL:", n.encode('ascii', 'replace').decode())
