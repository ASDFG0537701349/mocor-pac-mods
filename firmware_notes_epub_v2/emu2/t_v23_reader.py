"""v23 File Reader integration test: the real PAC code, driven through its window procedure (emu2).

Covers: labels + centre-key hints, EPUB reading/keys, OK -> menu, embedded typefaces (no text in the
margins, checked on the framebuffer), search (fixed: other chapter / not found), all document formats
(TXT encodings, DOCX headings -> contents, DOC, RTF code pages, HTML cp1255, FB2), text PDFs, scanned
PDFs as page pictures (JPEG / CCITT G4, zoom, scroll, page change, text toggle, unsupported JBIG2),
per-file position + settings persistence, heap/file leaks, stack.
usage: python -I t_v23_reader.py <pac>
"""
import io, os, shutil, struct, subprocess, sys, zipfile, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emu import Emu, Fault, FB
from PIL import Image, ImageDraw, ImageFont
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
SRC = os.path.join(ROOT, "epub_reader_v2")
PAC = sys.argv[1]
SIM = os.path.join(HERE, "sim23")
TC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
UP, DOWN, LEFT, RIGHT, LSK, OK, RSK = 0x01, 0x02, 0x03, 0x04, 0x05, 0x16, 0x17
K0, K1, K3, K4, K5, K6, K7, K8, K9, STAR, HASH = 0x07, 0x08, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12

# ------------------------------------------------------------------ app_t offsets from the compiler
def offsets():
    out = os.path.join(HERE, "imgdec_build"); os.makedirs(out, exist_ok=True)
    c = os.path.join(out, "offs.c")
    names = ["sel", "scroll", "pimg_on", "pimg_y", "pimg_h", "pimg_zoom", "top_line", "search_w", "search_wlen",
             "view", "pimg_w", "text_x", "text_w", "text_y", "text_h", "pimg_x"]
    open(c, "w").write("#include <stddef.h>\n#include \"epub_ui.c\"\nconst unsigned OFFS[] __attribute__((section(\".offs\"))) = {"
                       + ",".join(f"offsetof(app_t,{n})" for n in names) + ", offsetof(app_t,rec)+offsetof(bookrec_t,pad)};\n")
    o = os.path.join(out, "offs.o"); b = os.path.join(out, "offs.bin")
    subprocess.check_call([os.path.join(TC, "arm-none-eabi-gcc.exe"), "-mcpu=cortex-a7", "-mthumb", "-Os", "-ffreestanding",
                           "-fno-builtin", "-nostdlib", "-I", SRC, "-c", c, "-o", o])
    subprocess.check_call([os.path.join(TC, "arm-none-eabi-objcopy.exe"), "-O", "binary", "-j", ".offs", o, b])
    v = struct.unpack("<%dI" % (len(names) + 1), open(b, "rb").read())
    return dict(zip(names + ["rec_pad"], v))
OF = offsets()

results = []
def check(name, cond, detail=""):
    results.append((name, bool(cond)))
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)[:400]), flush=True)

# ------------------------------------------------------------------ test files
def W(path, data):
    p = os.path.join(SIM, *path.split("/")); os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, "wb").write(data if isinstance(data, bytes) else data.encode("utf-8"))

def docx(paras):
    body = ""
    for style, text in paras:
        ppr = f'<w:pPr><w:pStyle w:val="{style}"/></w:pPr>' if style else ""
        body += f"<w:p>{ppr}<w:r><w:t>{text}</w:t></w:r></w:p>"
    xml = ('<?xml version="1.0" encoding="UTF-8"?><w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
           f"<w:body>{body}</w:body></w:document>")
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", "<Types/>"); z.writestr("word/document.xml", xml)
    return b.getvalue()

def pdf(pages):
    """pages: list of dicts {content: bytes, image: (dict_str, data) or None, font: bool}"""
    objs = []                           # (num, bytes)
    def add(b): objs.append(b); return len(objs)
    kids = []
    pages_num = 2 + 3 * len(pages) + 2
    font = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")
    for pg in pages:
        res = f"/Font << /F1 {font} 0 R >>"
        if pg.get("image"):
            d, data = pg["image"]
            im = add(f"<< /Type /XObject /Subtype /Image {d} /Length {len(data)} >>\nstream\n".encode() + data + b"\nendstream")
            res += f" /XObject << /Im0 {im} 0 R >>"
        c = pg["content"]
        cn = add(f"<< /Length {len(c)} >>\nstream\n".encode() + c + b"\nendstream")
        kids.append(add(f"<< /Type /Page /Parent PAGES 0 R /MediaBox [0 0 595 842] /Resources << {res} >> /Contents {cn} 0 R >>".encode()))
    pn = add(f"<< /Type /Pages /Count {len(kids)} /Kids [{' '.join(f'{k} 0 R' for k in kids)}] >>".encode())
    root = add(f"<< /Type /Catalog /Pages {pn} 0 R >>".encode())
    out = b"%PDF-1.4\n"; offs = []
    for i, b in enumerate(objs, 1):
        b = b.replace(b"PAGES 0 R", f"{pn} 0 R".encode())
        offs.append(len(out)); out += f"{i} 0 obj\n".encode() + b + b"\nendobj\n"
    x = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode() + b"".join(f"{o:010d} 00000 n \n".encode() for o in offs)
    out += f"trailer << /Size {len(objs) + 1} /Root {root} 0 R >>\nstartxref\n{x}\n%%EOF\n".encode()
    return out

def scan_page(seed):
    im = Image.new("L", (1240, 1754), 255); d = ImageDraw.Draw(im)
    f = ImageFont.truetype(r"C:\Windows\Fonts\frank.ttf", 46)
    for i in range(24):
        d.text((1140, 120 + i * 64), "בראשית ברא אלהים את השמים ואת הארץ " + str(seed + i), fill=0, font=f, anchor="ra")
    d.rectangle([100, 1650, 1140, 1660], fill=0)
    return im

def jpeg_bytes(im):
    b = io.BytesIO(); im.save(b, "JPEG", quality=70); return b.getvalue()

def g4_bytes(im):
    b = io.BytesIO(); im.convert("1").save(b, "TIFF", compression="group4", tiffinfo={278: im.size[1]}); t = b.getvalue()
    ifd = struct.unpack("<I", t[4:8])[0]; n = struct.unpack("<H", t[ifd:ifd + 2])[0]; tags = {}
    for i in range(n):
        tag, typ, cnt, val = struct.unpack("<HHII", t[ifd + 2 + i * 12: ifd + 14 + i * 12])
        if typ == 3 and cnt == 1: val = struct.unpack("<H", t[ifd + 10 + i * 12: ifd + 12 + i * 12])[0]
        tags[tag] = val
    return t[tags[273]:tags[273] + tags[279]]

IMG_CONTENT = b"q 595 0 0 842 0 0 cm /Im0 Do Q"
def jpeg_img(im): return ("/Width 1240 /Height 1754 /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /DCTDecode", jpeg_bytes(im))
def g4_img(im): return ("/Width 1240 /Height 1754 /ColorSpace /DeviceGray /BitsPerComponent 1 /Filter /CCITTFaxDecode "
                         "/DecodeParms << /K -1 /Columns 1240 /Rows 1754 /BlackIs1 true >>", g4_bytes(im))

def make_sim():
    if os.path.exists(SIM): shutil.rmtree(SIM)
    shutil.copytree(os.path.join(HERE, "simB"), SIM)
    heb = "שלום עולם"
    W("E/Docs/a_utf8.txt", "\ufeff" + heb + " UTF-8\nשורה שנייה\n")
    W("E/Docs/b_cut.txt", "x" * 1023 + "אבג נכון\n")                         # Hebrew letter cut at the old 1 KB probe
    W("E/Docs/c_u16.txt", ("שלום UTF16 ללא BOM " * 3).encode("utf-16-le"))   # no BOM
    W("E/Docs/d_1255.txt", "טקסט בקידוד חלונות\n".encode("cp1255"))
    big = "".join(f"שורה מספר {i} עם עברית ABC\n" for i in range(5000))
    W("E/Docs/e_big.txt", big)
    W("E/Docs/f_doc.docx", docx([("Heading1", "פרק ראשון"), ("", "טקסט הפרק הראשון " * 120),
                                  ("Heading1", "פרק שני"), ("", "טקסט הפרק השני " * 120), ("Heading2", "סעיף קטן"), ("", "סוף")]))
    W("E/Docs/g_1255.rtf", r"{\rtf1\ansi\ansicpg1255 \'f9\'ec\'e5\'ed RTF}")
    W("E/Docs/h_1252.rtf", r"{\rtf1\ansi\ansicpg1252 caf\'e9 cr\'e8me\cell table\row}")
    W("E/Docs/i_1255.html", "<html><body><h1>כותרת</h1><p>דף בקידוד חלונות</p></body></html>".encode("cp1255"))
    W("E/Docs/j_book.fb2", '<?xml version="1.0" encoding="utf-8"?><FictionBook><body><section><title><p>פרק א</p></title>'
                           "<p>תוכן הספר</p></section></body><binary id=\"c\">QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVo=</binary></FictionBook>")
    shutil.copy(os.path.join(ROOT, "build_v21", "sim_uni", "E", "docs", "legacy.doc"), os.path.join(SIM, "E", "Docs", "k_legacy.doc"))
    W("E/Docs/z_bad.docx", b"PK\x03\x04garbage")
    for f in ("a_simple.pdf", "b_objstm.pdf", "d_garbage.pdf"):
        shutil.copy(os.path.join(ROOT, "build_v21", "simpdf", "E", "pdf", f), os.path.join(SIM, "E", "Pdf", f) if os.path.isdir(os.path.join(SIM, "E", "Pdf")) else (os.makedirs(os.path.join(SIM, "E", "Pdf")) or os.path.join(SIM, "E", "Pdf", f)))
    p1, p2, p3 = scan_page(1), scan_page(30), scan_page(60)
    W("E/Scan/s_jpeg.pdf", pdf([dict(content=IMG_CONTENT, image=jpeg_img(p1)), dict(content=IMG_CONTENT, image=jpeg_img(p2))]))
    W("E/Scan/s_g4.pdf", pdf([dict(content=IMG_CONTENT, image=g4_img(p3)), dict(content=IMG_CONTENT, image=g4_img(p1))]))
    W("E/Scan/s_mixed.pdf", pdf([dict(content=b"BT /F1 24 Tf 72 700 Td (Text page one) Tj ET"),
                                 dict(content=IMG_CONTENT, image=jpeg_img(p2)),
                                 dict(content=IMG_CONTENT, image=("/Width 100 /Height 100 /ColorSpace /DeviceGray /BitsPerComponent 1 /Filter /JBIG2Decode", b"\x97JB2" * 20))]))

# ------------------------------------------------------------------ driving helpers
max_stack = 0
def last_paint(e):
    """texts of the final paint (a key that runs a job draws the loading screen first)"""
    idx = max([i for i, t in enumerate(e.texts) if "טוען" in t["text"] or "Loading" in t["text"]], default=-1)
    return e.texts[idx + 1:]
def screen(e): return [t["text"] for t in last_paint(e)]
def press(e, k, n=1):
    global max_stack
    for _ in range(n):
        e.texts = []; e.key(k)
    max_stack = max(max_stack, e.stack_used())
    return screen(e)
def has(txts, s): return any(s in t for t in txts)
def u32(e, off): return struct.unpack("<I", e.mu.mem_read(e.wins[e.wid][1] + off, 4))[0]
def u8(e, off): return e.mu.mem_read(e.wins[e.wid][1] + off, 1)[0]
def i32(e, off): return struct.unpack("<i", e.mu.mem_read(e.wins[e.wid][1] + off, 4))[0]

def select_row(e, label, maxn=90):
    for _ in range(maxn):
        sel, scr = i32(e, OF["sel"]), i32(e, OF["scroll"])
        y = 44 + (sel - scr) * 26
        row = [t["text"] for t in last_paint(e) if t["rect"][1] == y]
        if any(label in r for r in row): return press(e, OK)
        press(e, DOWN)
    raise AssertionError("row not found: " + label + " / " + repr(screen(e)[:12]))

def body(e): return [t["text"] for t in last_paint(e) if 40 < t["rect"][1] < 300]
def foot(e): return [t["text"] for t in last_paint(e) if t["rect"][1] >= 300]

def fb(e):
    raw = bytes(e.mu.mem_read(FB, 240 * 320 * 2)); return struct.unpack("<%dH" % (240 * 320), raw)

def open_file(e, folder, name):
    """from the reader or home: menu -> open another file -> E:\\<folder>\\<name>"""
    s = screen(e)
    if u8(e, 12) == 2: press(e, OK); select_row(e, "פתח קובץ אחר")      # SC_READER -> menu
    elif has(s, "פתח קובץ"): select_row(e, "פתח קובץ")
    for _ in range(8):
        s = screen(e)
        if has(s, "בחר זיכרון") or has(s, "כרטיס זיכרון"): break
        press(e, RSK)
    select_row(e, "כרטיס זיכרון")
    select_row(e, folder)
    return select_row(e, name)

def all_text(e): return " ".join(screen(e))

# ------------------------------------------------------------------ run
make_sim()
e = Emu(PAC, SIM, lang_heb=True)
try:
    e.launch()
    s = screen(e)
    check("home: title 'קורא קבצים' and 'פתח קובץ...'", has(s, "קורא קבצים") and has(s, "פתח קובץ"), s)
    check("centre-key hint 'אישור' on the soft-key bar", any(t["text"] == "אישור" and t["rect"][1] >= 290 for t in e.texts), s)

    # ---- EPUB
    s = open_file(e, "Books", "עברית")
    s = select_row(e, "ספר בדיקה")
    check("Hebrew EPUB opens (text + RTL)", has(s, "בְּרֵאשִׁית") and all(t["align"] == 7 for t in e.texts if "בְּרֵאשִׁית" in t["text"]), s[:6])
    f0 = foot(e)
    s = press(e, RIGHT)
    check("RIGHT = next page", foot(e) != f0, (f0, foot(e)))
    s = press(e, LEFT)
    check("LEFT = previous page", foot(e) == f0, (f0, foot(e)))
    s = press(e, OK)
    check("OK in the reader opens the menu (spec)", u8(e, 12) != 2 and has(s, "המשך קריאה") and has(s, "חיפוש במסמך"), s[:8])
    s = press(e, RSK)

    # ---- search (fixed): word in chapter 3 from chapter 1, then not found
    def search(word):
        w = word.encode("utf-16-le")
        base = e.wins[e.wid][1]
        e.mu.mem_write(base + OF["search_w"], w + b"\0\0"); e.mu.mem_write(base + OF["search_wlen"], bytes([len(word)]))
        press(e, OK); select_row(e, "חפש את הבא")
        return screen(e)
    s = search("[מפה]")
    check("search finds a word in another chapter and shows it", has(s, "נמצא") and u8(e, 2988 + 110) == 2 and any("[מפה]" in t for t in body(e)), s[-5:])
    s = search("zzqqxx")
    check("search not found: message, page still shown (no empty page)", has(s, "לא נמצא") and len(body(e)) > 3, s[-5:])
    s = press(e, K1); s = press(e, K1)

    # ---- typeface + size: framebuffer margins
    press(e, OK); select_row(e, "הגדרות תצוגה")
    for _ in range(9): press(e, DOWN)                          # S_TYPEFACE
    s = press(e, RIGHT)
    check("typeface choices: Frank Ruehl", has(s, "פרנק-ריהל"), s)
    press(e, RSK)
    if u8(e, 12) != 2: press(e, RSK)
    for _ in range(6): press(e, HASH)                          # bigger text: up to 26 px (embedded sizes)
    px = fb(e)
    tx, tw, ty, th = (i32(e, OF[k]) for k in ("text_x", "text_w", "text_y", "text_h"))
    bg = px[(ty + 5) * 240 + 0]
    out_l = sum(1 for y in range(ty, ty + th) for x in range(0, tx) if px[y * 240 + x] != bg)
    out_r = sum(1 for y in range(ty, ty + th) for x in range(tx + tw, 236) if px[y * 240 + x] != bg)
    inside = sum(1 for y in range(ty, ty + th) for x in range(tx, tx + tw) if px[y * 240 + x] != bg)
    vpx = e.mu.mem_read(e.wins[e.wid][1] + OF["view"], 8)
    check(f"Frank Ruehl {vpx[0]}px drawn by the bitmap engine (pixels in text area: {inside})", inside > 3000 and vpx[0] == 26, (inside, vpx[0]))
    check("no text pixels in the margins at the largest size (lines re-wrapped)", out_l == 0 and out_r == 0, (out_l, out_r, tx, tw))
    s = press(e, HASH)
    check("size limit reached -> message, no change", has(s, "גודל הטקסט המרבי"), s[-3:])
    for _ in range(4): press(e, STAR)
    saved_px = e.mu.mem_read(e.wins[e.wid][1] + OF["view"], 1)[0]
    # back to the phone font (the rest of the test reads the text the firmware draws)
    press(e, OK); select_row(e, "הגדרות תצוגה")
    for _ in range(9): press(e, DOWN)
    s = press(e, LEFT)
    check("typeface back to 'גופן המכשיר'", has(s, "גופן המכשיר"), s)
    press(e, RSK)
    if u8(e, 12) != 2: press(e, RSK)

    # ---- documents
    cases = [("a_utf8.txt", "שלום עולם"), ("b_cut.txt", "אבג נכון"), ("c_u16.txt", "UTF16 ללא BOM"), ("d_1255.txt", "טקסט בקידוד חלונות"),
             ("f_doc.docx", "טקסט הפרק הראשון"), ("g_1255.rtf", "שלום RTF"), ("h_1252.rtf", "café crème | table"),
             ("i_1255.html", "דף בקידוד חלונות"), ("j_book.fb2", "תוכן הספר")]
    for name, want in cases:
        s = open_file(e, "Docs", name)
        txt = " ".join(body(e))
        for _ in range(8):                                    # text further down (b_cut.txt): page on
            if want in txt: break
            press(e, RIGHT); txt = " ".join(body(e))
        check(f"{name}: opens and shows '{want}'", want in txt and "\ufffd" not in txt, txt[:120])
        if name == "j_book.fb2":
            check("FB2: <binary> picture data not shown as text", "QUJD" not in txt, txt[:100])
        if name == "f_doc.docx":
            s = press(e, K7)
            check("DOCX headings become the table of contents (full titles)", has(s, "פרק ראשון") and has(s, "פרק שני") and has(s, "סעיף קטן")
                  and not has(s, "חלק 1"), s)
            press(e, RSK)
    s = open_file(e, "Docs", "e_big.txt")
    bad = [t for t in body(e) if "\ufffd" in t]
    check("big TXT (5000 lines, several parts) opens", has(s, "שורה מספר 0"), s[:4])
    for _ in range(3): press(e, K3)
    check("big TXT: part boundaries on line ends (no broken characters/lines)", not [t for t in body(e) if "\ufffd" in t] and all(("שורה מספר" in t) or t.strip() == "ABC" for t in body(e) if t.strip()), body(e)[:4])
    s = open_file(e, "Docs", "k_legacy.doc")
    check("legacy .doc (Word 97) shows text", any(any("\u05d0" <= ch <= "\u05ea" or ch.isalpha() for ch in t) for t in body(e)), s[:5])
    s = open_file(e, "Docs", "z_bad.docx")
    check("damaged DOCX -> error message, no crash", has(s, "שגיאה"), s[:4])
    press(e, OK)

    # ---- text PDF
    s = open_file(e, "Pdf", "a_simple.pdf")
    check("text PDF -> text view (no page picture)", u8(e, OF["pimg_on"]) == 0 and len(body(e)) > 0, s[:5])
    s = open_file(e, "Pdf", "d_garbage.pdf")
    check("garbage PDF -> error, no crash", has(s, "שגיאה"), s[:4])
    press(e, OK)

    # ---- scanned PDF (JPEG)
    s = open_file(e, "Scan", "s_jpeg.pdf")
    on, w, h, y = u8(e, OF["pimg_on"]), u32(e, OF["pimg_w"]), u32(e, OF["pimg_h"]), i32(e, OF["pimg_y"])
    px = fb(e)
    dark = sum(1 for p in px[40 * 240: 300 * 240] if (p >> 11) < 12) / (260 * 240)
    check(f"scanned JPEG page shown as the real page picture ({w}x{h}, dark {dark:.3f})", on == 1 and w == 240 and 330 <= h <= 345 and 0.01 < dark < 0.35, (on, w, h, dark))
    check("page footer: 'דף 1/2' and zoom 100%", has(s, "דף 1/2") and has(s, "100%"), foot(e))
    s = press(e, DOWN)
    check("DOWN scrolls inside the page", i32(e, OF["pimg_y"]) > y, i32(e, OF["pimg_y"]))
    s = press(e, HASH)
    check("# = real zoom (page decoded again at 150%: 360 px wide)", u32(e, OF["pimg_w"]) == 360 and has(s, "150%"), (u32(e, OF["pimg_w"]), foot(e)))
    x0 = i32(e, OF["pimg_x"]); s = press(e, K6)
    check("6 pans sideways when zoomed", i32(e, OF["pimg_x"]) > x0, i32(e, OF["pimg_x"]))
    s = press(e, HASH); s = press(e, HASH); s = press(e, HASH)
    check("zoom 400% (960 px) works", u32(e, OF["pimg_w"]) == 960, u32(e, OF["pimg_w"]))
    s = press(e, HASH)
    check("zoom limit -> message", has(s, "זום מרבי"), s[-3:])
    for _ in range(4): press(e, STAR)
    s = press(e, RIGHT)
    check("RIGHT -> next PDF page (picture)", has(s, "דף 2/2") and u8(e, OF["pimg_on"]) == 1, foot(e))
    for _ in range(3): press(e, DOWN)
    ysaved = i32(e, OF["pimg_y"])
    s = press(e, K0)
    check("bookmark on a scanned page", has(s, "סימניה נוספה"), s[-2:])
    s = press(e, OK); s = select_row(e, "הצג כטקסט")
    check("menu 'הצג כטקסט' switches the page to text view", u8(e, OF["pimg_on"]) == 0, u8(e, OF["pimg_on"]))
    s = press(e, OK); s = select_row(e, "הצג עמוד מקורי")
    check("menu 'הצג עמוד מקורי' switches back to the picture", u8(e, OF["pimg_on"]) == 1, u8(e, OF["pimg_on"]))
    for _ in range(3): press(e, DOWN)
    ysaved = i32(e, OF["pimg_y"])

    # ---- CCITT G4 scanned PDF
    s = open_file(e, "Scan", "s_g4.pdf")
    px = fb(e)
    dark = sum(1 for p in px[40 * 240: 300 * 240] if (p >> 11) < 12) / (260 * 240)
    check(f"scanned CCITT G4 page shown as a picture (dark {dark:.3f})", u8(e, OF["pimg_on"]) == 1 and 0.01 < dark < 0.35, (u8(e, OF["pimg_on"]), dark))
    s = press(e, OK); select_row(e, "מצב לילה")
    px2 = fb(e)
    dark2 = sum(1 for p in px2[40 * 240: 300 * 240] if (p >> 11) < 12) / (260 * 240)
    check("night mode inverts the page picture", dark2 > 0.6, dark2)
    press(e, OK); select_row(e, "מצב יום")

    # ---- mixed PDF: text page, picture page, unsupported JBIG2 page
    s = open_file(e, "Scan", "s_mixed.pdf")
    check("mixed PDF page 1 (has text) -> text", u8(e, OF["pimg_on"]) == 0 and has(s, "Text page one"), s[:5])
    s = press(e, RIGHT)
    check("mixed PDF page 2 (scan) -> picture automatically", u8(e, OF["pimg_on"]) == 1, foot(e))
    s = press(e, RIGHT)
    check("JBIG2 page -> clear message, text fallback, no crash", u8(e, OF["pimg_on"]) == 0 and has(s, "אינו נתמך"), s[-4:])

    # ---- reopen the JPEG scan: per-file position restored (page 2, same y)
    s = open_file(e, "Scan", "s_jpeg.pdf")
    check("per-file position restored on a scanned PDF (page 2, same scroll)", has(s, "דף 2/2") and i32(e, OF["pimg_y"]) == ysaved, (foot(e), i32(e, OF["pimg_y"]), ysaved))
    e.msg(0xF022)
    check("close: all heap freed", len(e.blocks) == 0, f"{len(e.blocks)} blocks")
    check("close: no open files", not e.files and not e.finds, (e.files, e.finds))
    print("peak heap", e.peak_heap, "max alloc", getattr(e, "max_alloc", 0))
except Fault as f:
    check("NO CPU FAULT / MEMORY VIOLATION (session 1)", False, str(f))
except AssertionError as a:
    check("navigation", False, str(a))
max_stack = max(max_stack, e.stack_used())

# ---- session 2: preferences persisted (typeface Frank kept as default after restart)
e = Emu(PAC, SIM, lang_heb=True)
try:
    e.launch()
    vb = e.mu.mem_read(e.wins[e.wid][1] + OF["view"], 8)
    check(f"restart: text size {saved_px}px and phone typeface kept", vb[0] == saved_px and ((vb[6] >> 1) & 7) == 0, (list(vb), saved_px))
    e.msg(0xF022)
    check("session 2: heap freed", len(e.blocks) == 0, len(e.blocks))
except Fault as f:
    check("NO CPU FAULT (session 2)", False, str(f))
except AssertionError as a:
    check("navigation (session 2)", False, str(a))
max_stack = max(max_stack, e.stack_used())

print("max app stack:", max_stack)
check("app stack below 6 KB", max_stack < 6144, max_stack)
p = sum(1 for _, ok in results if ok)
print(f"RESULT {p}/{len(results)} passed")
