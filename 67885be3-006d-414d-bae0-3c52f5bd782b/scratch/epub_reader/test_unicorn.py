import os
import struct
import zipfile
from unicorn import *
from unicorn.arm_const import *

SCRATCH = r"C:\Users\משתמש\.gemini\antigravity\brain\67885be3-006d-414d-bae0-3c52f5bd782b\scratch\epub_reader"
UNPACKED_IMG = r"C:\Users\משתמש\.gemini\antigravity\brain\67885be3-006d-414d-bae0-3c52f5bd782b\scratch\unpacked\EXEC_USER_IMAGE.bin"
BIN_PATH = os.path.join(SCRATCH, "epub_reader.bin")
SD_ROOT  = os.path.join(SCRATCH, "sim_sd")

# 1. Create a real compressed Hebrew + English test EPUB in sim_sd/EPUB/test_book.epub
os.makedirs(os.path.join(SD_ROOT, "EPUB"), exist_ok=True)
epub_path = os.path.join(SD_ROOT, "EPUB", "test_book.epub")

container_xml = '''<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>'''

content_opf = '''<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="2.0">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:title>ספר בדיקה - קורא EPUB</dc:title>
  </metadata>
  <manifest>
    <item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
    <item id="ch1" href="Text/ch1.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch2" href="Text/ch2.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine toc="ncx">
    <itemref idref="ch1"/>
    <itemref idref="ch2"/>
  </spine>
</package>'''

toc_ncx = '''<?xml version="1.0" encoding="UTF-8"?>
<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1">
  <navMap>
    <navPoint id="n1" playOrder="1"><navLabel><text>פרק א - בראשית</text></navLabel><content src="Text/ch1.xhtml"/></navPoint>
    <navPoint id="n2" playOrder="2"><navLabel><text>פרק ב - שמות</text></navLabel><content src="Text/ch2.xhtml"/></navPoint>
  </navMap>
</ncx>'''

ch1_xhtml = '''<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Ch1</title><style>p{color:red}</style></head>
<body>
  <h1>פֶּרֶק א&apos; &mdash; בְּרֵאשִׁית</h1>
  <p>בְּרֵאשִׁית בָּרָא אֱלֹהִים אֵת הַשָּׁמַיִם וְאֵת הָאָרֶץ. וְהָאָרֶץ הָיְתָה תֹהוּ וָבֹהוּ &amp; וְחֹשֶׁךְ עַל פְּנֵי תְהוֹם.</p>
  <p>זהו טקסט בדיקה בעברית עם ניקוד ויישויות HTML כגון &#1488;&#1489;&#1490; וגם מילים ארוכות לבדיקת שבירת שורות אוטומטית על מסך המכשיר 240 על 320 פיקסלים.</p>
</body></html>'''

ch2_xhtml = '''<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
  <h2>פרק שני — English &amp; Hebrew</h2>
  <p>This is chapter two with mixed English text and Hebrew: שלום עליכם ובהצלחה בקריאת ספרים בפורמט EPUB במכשיר הכשר.</p>
</body></html>'''

with zipfile.ZipFile(epub_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
    zf.writestr("mimetype", "application/epub+zip", compress_type=zipfile.ZIP_STORED)
    zf.writestr("META-INF/container.xml", container_xml)
    zf.writestr("OEBPS/content.opf", content_opf)
    zf.writestr("OEBPS/toc.ncx", toc_ncx)
    zf.writestr("OEBPS/Text/ch1.xhtml", ch1_xhtml)
    zf.writestr("OEBPS/Text/ch2.xhtml", ch2_xhtml)

# 2. Load UserImg + epub_reader.bin into Unicorn
with open(UNPACKED_IMG, "rb") as f:
    ui = bytearray(f.read())
with open(BIN_PATH, "rb") as f:
    epb = f.read()

CAVE_OFF = 0xEC0100
ui[CAVE_OFF:CAVE_OFF + len(epb)] = epb

mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
# Enable VFP/CPACR just in case
ROM_BASE = 0x88000000
ROM_SIZE = 0x01000000
HEAP_BASE = 0x81000000
HEAP_SIZE = 0x00400000
STACK_BASE = 0x82000000
STACK_SIZE = 0x00020000
FB_ADDR = 0x81300000

mu.mem_map(ROM_BASE, ROM_SIZE)
mu.mem_write(ROM_BASE, bytes(ui))
mu.mem_map(HEAP_BASE, HEAP_SIZE)
mu.mem_map(STACK_BASE, STACK_SIZE)
mu.mem_map(0x88F0E68C & ~0xFFF, 0x2000) if False else None

# Simple bump allocator with free tracking
heap_ptr = HEAP_BASE
allocs = {}
open_files = {}
next_fh = 0x100
find_iters = {}
next_find = 0x500
windows = {}
next_win = 0x7001

drawn_texts = []
lcd_flushes = 0

def read_wstr(addr):
    out = []
    while True:
        ch, = struct.unpack("<H", mu.mem_read(addr, 2))
        if ch == 0: break
        out.append(chr(ch))
        addr += 2
    return "".join(out)

def write_wstr(addr, s):
    data = s.encode("utf-16le") + b"\x00\x00"
    mu.mem_write(addr, data)

def map_host_path(wpath):
    p = wpath.replace("E:\\", SD_ROOT + "\\").replace("e:\\", SD_ROOT + "\\")
    p = p.replace("D:\\", SD_ROOT + "\\").replace("d:\\", SD_ROOT + "\\")
    return p

# OS API stubs at exact addresses
STUBS = {
    0x880A1D3C: "SCI_ALLOCA",
    0x880A1D4C: "SCI_FREE",
    0x88364010: "MMK_CreateWin",
    0x8836674E: "MMK_CloseWin",
    0x883652D8: "MMK_GetWinAddData",
    0x88365EE8: "MMK_SendMsg",
    0x885F449C: "MMIDEFAULT_TurnOnBackLight",
    0x885F44EE: "MMIDEFAULT_AllowTurnOffBackLight",
    0x88B4A610: "GUIWIN_SetSoftkeyDisplay",
    0x88B4A60C: "GUIWIN_SetTitleDisplay",
    0x88B4A670: "GUIWIN_SetStbState",
    0x88B50CE8: "MMI_GetLabelTextByLang",
    0x88090C18: "GUILCD_GetPixelFormat",
    0x88B4BD2C: "GUILCD_GetLayerInfo",
    0x882EC080: "GUILCD_InvalidateRect",
    0x8833C680: "GUISTR_STYLE_Init",
    0x880B6E96: "GUISTR_DrawTextInRect",
    0x880B7202: "GUISTR_LineBreak",
    0x885D4402: "SFS_CreateFile",
    0x885D45B4: "SFS_CloseFile",
    0x885D4E1C: "SFS_GetFileSize",
    0x885D4E4E: "SFS_ReadFile",
    0x885D4EA6: "SFS_WriteFile",
    0x885D4F3A: "SFS_SetFilePointer",
    0x885D4696: "SFS_DeleteFile",
    0x885D5040: "SFS_FindFirstFile",
    0x885D5340: "SFS_FindNextFile",
    0x885D537E: "SFS_FindClose",
}

def hook_code(uc, address, size, user_data):
    global heap_ptr, next_fh, next_find, next_win, lcd_flushes
    if address in STUBS:
        name = STUBS[address]
        r0 = uc.reg_read(UC_ARM_REG_R0)
        r1 = uc.reg_read(UC_ARM_REG_R1)
        r2 = uc.reg_read(UC_ARM_REG_R2)
        r3 = uc.reg_read(UC_ARM_REG_R3)
        sp = uc.reg_read(UC_ARM_REG_SP)
        lr = uc.reg_read(UC_ARM_REG_LR)

        if name == "SCI_ALLOCA":
            sz = (r0 + 15) & ~15
            ptr = heap_ptr
            heap_ptr += sz
            allocs[ptr] = sz
            uc.reg_write(UC_ARM_REG_R0, ptr)
        elif name == "SCI_FREE":
            if r0 in allocs:
                del allocs[r0]
        elif name == "MMK_CreateWin":
            wid = next_win; next_win += 1
            wt0, win_proc, wt1, wid_const = struct.unpack("<4I", uc.mem_read(r0, 16))
            windows[wid] = (win_proc, r1)
            uc.reg_write(UC_ARM_REG_R0, wid)
        elif name == "MMK_CloseWin":
            uc.reg_write(UC_ARM_REG_R0, 1)
        elif name == "MMK_GetWinAddData":
            uc.reg_write(UC_ARM_REG_R0, windows.get(r0, (0, 0))[1])
        elif name == "MMI_GetLabelTextByLang":
            # Return Hebrew text for 0x40000019 so is_heb = 1
            heb = "עברית".encode("utf-16le") + b"\x00\x00"
            buf = heap_ptr; heap_ptr += 32
            uc.mem_write(buf, heb)
            uc.mem_write(r1, struct.pack("<IHH", buf, 5, 0))
            uc.reg_write(UC_ARM_REG_R0, 1)
        elif name == "GUILCD_GetPixelFormat":
            uc.reg_write(UC_ARM_REG_R0, 9) # RGB565
        elif name == "GUILCD_GetLayerInfo":
            uc.mem_write(r1, struct.pack("<I", 240))
            uc.mem_write(r2, struct.pack("<I", 240))
            uc.mem_write(r3, struct.pack("<I", 320))
            fb_ptr_out, = struct.unpack("<I", uc.mem_read(sp, 4))
            uc.mem_write(fb_ptr_out, struct.pack("<I", FB_ADDR))
            uc.reg_write(UC_ARM_REG_R0, 1)
        elif name in ("GUIWIN_SetSoftkeyDisplay", "GUIWIN_SetTitleDisplay", "GUIWIN_SetStbState"):
            assert r0 in windows, f"{name} called with invalid win_id={r0:#x}!"
        elif name == "GUILCD_InvalidateRect":
            assert r0 == 0x88F0E68C, f"Bad dev ptr {r0:#x}"
            assert r1 == 0x00120000 and r2 == 0x013F00EF, f"Bad InvalidateRect by-val rect r1={r1:#x} r2={r2:#x}"
            lcd_flushes += 1
        elif name == "GUISTR_STYLE_Init":
            uc.mem_write(r0, struct.pack("<IHHI", r2, r3 & 0xffff, 0, r1))
        elif name == "GUISTR_DrawTextInRect":
            rect = struct.unpack("<4h", uc.mem_read(r1, 8))
            wptr, wlen, _ = struct.unpack("<IHH", uc.mem_read(r3, 8))
            style_font, style_col, _, style_align = struct.unpack("<IHHI", uc.mem_read(uc.mem_read(sp, 4)[:4] if False else struct.unpack("<I", uc.mem_read(sp, 4))[0], 12))
            txt = uc.mem_read(wptr, wlen * 2).decode("utf-16le", errors="replace")
            drawn_texts.append((rect, style_font, hex(style_col), style_align, txt))
        elif name == "GUISTR_LineBreak":
            max_px, out_chars_p, out_px_p, _ = struct.unpack("<4I", uc.mem_read(sp, 16))
            font, = struct.unpack("<I", uc.mem_read(r0, 4))
            char_w = max(6, font // 2)
            fit = min(r2, max(1, max_px // char_w))
            # Try breaking at space if cut mid-word
            wbytes = uc.mem_read(r1, r2 * 2).decode("utf-16le", errors="replace")
            if fit < r2:
                sp_idx = wbytes[:fit+1].rfind(" ")
                if sp_idx > 0:
                    fit = sp_idx + 1
            uc.mem_write(out_chars_p, struct.pack("<H", fit))
            uc.mem_write(out_px_p, struct.pack("<H", fit * char_w))
            uc.reg_write(UC_ARM_REG_R0, 1)
        elif name == "SFS_CreateFile":
            hp = map_host_path(read_wstr(r0))
            if r1 == 0x31:
                if os.path.isfile(hp):
                    fh = next_fh; next_fh += 1
                    open_files[fh] = open(hp, "rb")
                    uc.reg_write(UC_ARM_REG_R0, fh)
                else:
                    uc.reg_write(UC_ARM_REG_R0, 0)
            else:
                os.makedirs(os.path.dirname(hp), exist_ok=True)
                fh = next_fh; next_fh += 1
                open_files[fh] = open(hp, "wb")
                uc.reg_write(UC_ARM_REG_R0, fh)
        elif name == "SFS_CloseFile":
            if r0 in open_files:
                open_files[r0].close()
                del open_files[r0]
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_GetFileSize":
            f = open_files[r0]
            cur = f.tell(); f.seek(0, 2); sz = f.tell(); f.seek(cur, 0)
            uc.mem_write(r1, struct.pack("<I", sz))
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_ReadFile":
            out_rd, = struct.unpack("<I", uc.mem_read(sp, 4)) if False else (r3, )
            data = open_files[r0].read(r2)
            uc.mem_write(r1, data)
            uc.mem_write(r3, struct.pack("<I", len(data)))
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_WriteFile":
            data = bytes(uc.mem_read(r1, r2))
            open_files[r0].write(data)
            uc.mem_write(r3, struct.pack("<I", len(data)))
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_SetFilePointer":
            origin, = struct.unpack("<I", uc.mem_read(sp, 4))
            open_files[r0].seek(r2, origin)
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_FindFirstFile":
            import glob
            hp = map_host_path(read_wstr(r0))
            matches = glob.glob(hp)
            if matches:
                fh = next_find; next_find += 1
                find_iters[fh] = (matches, 0)
                m = matches[0]
                is_dir = 0x10 if os.path.isdir(m) else 0
                uc.mem_write(r1 + 0x14, struct.pack("<H", is_dir))
                write_wstr(r1 + 0x1C, os.path.basename(m))
                uc.reg_write(UC_ARM_REG_R0, fh)
            else:
                uc.reg_write(UC_ARM_REG_R0, 0)
        elif name == "SFS_FindNextFile":
            matches, idx = find_iters[r0]
            idx += 1
            if idx < len(matches):
                find_iters[r0] = (matches, idx)
                m = matches[idx]
                is_dir = 0x10 if os.path.isdir(m) else 0
                uc.mem_write(r1 + 0x14, struct.pack("<H", is_dir))
                write_wstr(r1 + 0x1C, os.path.basename(m))
                uc.reg_write(UC_ARM_REG_R0, 0)
            else:
                uc.reg_write(UC_ARM_REG_R0, 1)
        elif name == "SFS_FindClose":
            find_iters.pop(r0, None)
            uc.reg_write(UC_ARM_REG_R0, 0)

        uc.reg_write(UC_ARM_REG_PC, lr)

mu.hook_add(UC_HOOK_CODE, hook_code)

def call_thumb(addr, r0=0, r1=0, r2=0, r3=0):
    sp = STACK_BASE + STACK_SIZE - 0x100
    mu.reg_write(UC_ARM_REG_SP, sp)
    mu.reg_write(UC_ARM_REG_R0, r0)
    mu.reg_write(UC_ARM_REG_R1, r1)
    mu.reg_write(UC_ARM_REG_R2, r2)
    mu.reg_write(UC_ARM_REG_R3, r3)
    stop_addr = ROM_BASE + 0xEC0000
    mu.reg_write(UC_ARM_REG_LR, stop_addr | 1)
    mu.emu_start(addr | 1, stop_addr)
    return mu.reg_read(UC_ARM_REG_R0)

# Test 1: EpubLabelHook with 0x4000F001
str_buf = HEAP_BASE + 0x380000
res = call_thumb(0x88EC0120, r0=0x4000F001, r1=str_buf)
wptr, wlen, _ = struct.unpack("<IHH", mu.mem_read(str_buf, 8))
label = mu.mem_read(wptr, wlen * 2).decode("utf-16le")
print(f"LabelHook(0x4000F001) -> rc={res}, label={label!r}")

# Test 2: EpubMenuHook with 0x000b0b00
res = call_thumb(0x88EC0100, r2=0x000b0b00)
print(f"MenuHook(0x000b0b00) -> rc={res}, created windows={list(windows.keys())}")

wid = list(windows.keys())[0]
win_proc, ctx_ptr = windows[wid]

# Send MSG_OPEN_WINDOW (0xF021) + MSG_FULL_PAINT (0xF024)
res = call_thumb(win_proc, r0=wid, r1=0xF021)
print(f"MSG_OPEN_WINDOW -> rc={res}")
drawn_texts.clear()
res = call_thumb(win_proc, r0=wid, r1=0xF024)
print(f"MSG_FULL_PAINT -> rc={res}, flushes={lcd_flushes}, lines_drawn={len(drawn_texts)}")
for r, f, c, a, t in drawn_texts:
    print(f"  [{r[0]:3d},{r[1]:3d}] f={f} col={c} al={a}: {t!r}")

# Test 3: Open Menu (KEY_LSK = 0xFA05), go down to Settings (7 presses), open Settings, toggle Night Mode & Nikud!
call_thumb(win_proc, r0=wid, r1=0xFA05) # Menu
for _ in range(7):
    call_thumb(win_proc, r0=wid, r1=0xFA02) # Down to Settings
call_thumb(win_proc, r0=wid, r1=0xFA16) # OK -> Settings
drawn_texts.clear()
call_thumb(win_proc, r0=wid, r1=0xF024)
print("\n=== Settings Screen ===")
for r, f, c, a, t in drawn_texts:
    print(f"  [{r[0]:3d},{r[1]:3d}] {t!r}")

# Toggle Show Nikud (row 4) and View Mode (row 2 -> Night Mode)
call_thumb(win_proc, r0=wid, r1=0xFA02) # row 1
call_thumb(win_proc, r0=wid, r1=0xFA02) # row 2 (view mode)
call_thumb(win_proc, r0=wid, r1=0xFA16) # -> Night mode
call_thumb(win_proc, r0=wid, r1=0xFA02) # row 3
call_thumb(win_proc, r0=wid, r1=0xFA02) # row 4 (nikud)
call_thumb(win_proc, r0=wid, r1=0xFA16) # -> Hide nikud
call_thumb(win_proc, r0=wid, r1=0xFA17) # RSK -> back to reader

drawn_texts.clear()
call_thumb(win_proc, r0=wid, r1=0xF024)
print("\n=== Reader Screen (Night Mode, Nikud Hidden) ===")
for r, f, c, a, t in drawn_texts:
    print(f"  [{r[0]:3d},{r[1]:3d}] col={c} al={a}: {t!r}")

# Test 4: Next chapter (KEY_6 = 0xFA0D) + Bookmark (KEY_0 = 0xFA07)
call_thumb(win_proc, r0=wid, r1=0xFA0D) # Ch2
call_thumb(win_proc, r0=wid, r1=0xFA07) # Bookmark
drawn_texts.clear()
call_thumb(win_proc, r0=wid, r1=0xF024)
print("\n=== Chapter 2 Screen ===")
for r, f, c, a, t in drawn_texts:
    print(f"  [{r[0]:3d},{r[1]:3d}] col={c} al={a}: {t!r}")

# Close window and check memory leaks!
call_thumb(win_proc, r0=wid, r1=0xF022)
print(f"\nAfter MSG_CLOSE_WINDOW: remaining allocations={len(allocs)}")
print("Saved files in sim_sd:", os.listdir(SD_ROOT))

# Test 5: Also verify fixed PAC has valid SMS signature hooks + test SmsSetAutoSignatureHook
import subprocess
nm_out = subprocess.check_output([r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-nm.exe", os.path.join(SCRATCH, "epub_reader.elf")], text=True)
syms = {l.split()[2]: int(l.split()[0], 16) for l in nm_out.splitlines() if len(l.split()) >= 3}

nv_written = {}
def sms_nv_hook(uc, address, size, user_data):
    if address == 0x88B50E7C: # MMINV_WRITE(id, buf)
        r0 = uc.reg_read(UC_ARM_REG_R0)
        r1 = uc.reg_read(UC_ARM_REG_R1)
        nv_written[r0] = bytes(uc.mem_read(r1, 40))
        uc.reg_write(UC_ARM_REG_R0, 0)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    elif address == 0x885EE7D4: # GetAutoSigFlag
        uc.reg_write(UC_ARM_REG_R0, 1)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    elif address == 0x885EE814: # GetAutoSignature
        r0 = uc.reg_read(UC_ARM_REG_R0)
        raw = nv_written.get(0x70016, b"\x00"*40)
        uc.mem_write(r0, raw)
        wstr = raw.decode("utf-16le").split("\x00", 1)[0]
        uc.reg_write(UC_ARM_REG_R0, len(wstr))
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

mu.hook_add(UC_HOOK_CODE, sms_nv_hook)
mu.mem_map(0x81ACC000, 0x2000)
mu.mem_write(0x81ACCD44 + 0xBC8, struct.pack("<I", 0))

# Test empty signature (NULL, 0) -> must write 40 zero bytes, status=0!
call_thumb(syms["SmsSetAutoSignatureHook"], r0=0, r1=0)
assert nv_written[0x70016] == b"\x00" * 40, "Empty signature did not zero NV!"
assert call_thumb(syms["SmsAutoSigStatusHook"]) == 0, "Empty signature should return status=0!"

# Test dirty buffer with short len=2 ("Hi" followed by stale garbage "XXXX") -> only "Hi" saved!
sbuf = HEAP_BASE + 0x390000
mu.mem_write(sbuf, "HiXXXXXX".encode("utf-16le"))
call_thumb(syms["SmsSetAutoSignatureHook"], r0=sbuf, r1=2)
assert nv_written[0x70016] == ("Hi".encode("utf-16le") + b"\x00" * 36), "Tail garbage leaked into NV!"
assert call_thumb(syms["SmsAutoSigStatusHook"]) == 1, "Non-empty signature should return status=1!"
print("SMS Auto-Signature hooks verified cleanly!")
