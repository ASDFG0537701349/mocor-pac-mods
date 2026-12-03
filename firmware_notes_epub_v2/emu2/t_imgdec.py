"""Unit test of epub_reader_v2/img_dec.c (scanned-page decoders), run as ARM code in the emu2 harness.

The decoder is linked alone at 0x88EC0100 (overlay on the given PAC) and called with test images made
by Pillow/libtiff; results are compared pixel by pixel with Pillow's own decoding.
usage: python -I t_imgdec.py <pac>
"""
import io, os, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emu import Emu, Fault, HEAP
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, "..", "..", "epub_reader_v2"))
TC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
OUT = os.path.join(HERE, "imgdec_build"); os.makedirs(OUT, exist_ok=True)
PAC = sys.argv[1]
CF = ["-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-Os", "-Wall", "-Wextra", "-Werror", "-ffreestanding",
      "-fno-builtin", "-nostdlib", "-nostartfiles", "-fno-tree-loop-distribute-patterns"]
LD = os.path.join(OUT, "t.ld")
open(LD, "w").write("SECTIONS { .text 0x88EC0100 : { *(.text*) *(.rodata*) } /DISCARD/ : { *(.ARM.exidx*) *(.comment) *(.note*) } }\n")
elf = os.path.join(OUT, "t.elf"); binf = os.path.join(OUT, "t.bin")
subprocess.check_call([os.path.join(TC, "arm-none-eabi-gcc.exe"), *CF, "-T", LD, "-Wl,-e,img_decode",
                       *[os.path.join(SRC, f) for f in ("img_dec.c", "util.c", "inflate.c")], "-lgcc", "-o", elf])
subprocess.check_call([os.path.join(TC, "arm-none-eabi-objcopy.exe"), "-O", "binary", "-j", ".text", elf, binf])
syms = {}
for line in subprocess.check_output([os.path.join(TC, "arm-none-eabi-nm.exe"), elf], text=True).splitlines():
    p = line.split()
    if len(p) == 3: syms[p[2]] = int(p[0], 16) & ~1
FN = syms["img_decode"]

results = []
def check(name, ok, detail=""):
    results.append(ok)
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  :: " + str(detail)[:300]))

IMGF_RAW, IMGF_DCT, IMGF_CCITT, IMGF_JBIG2 = 0, 1, 2, 3

def run(info, data, ow, max_bytes=8 << 20):
    """info: dict of img_info_t fields; returns (rc, w, h, bytes or None, leaked_blocks)"""
    e = Emu(PAC, os.path.join(HERE, "simB"), overlay=binf, fast=True)
    base = HEAP + 0x1800000                       # scratch area far above the emulated heap blocks
    ii = struct.pack("<IIIIBBBBBBbBBBBB", info.get("w", 0), info.get("h", 0), info.get("cols", 0), info.get("rows", 0),
                     info.get("bpc", 8), info.get("ncomp", 1), info["filter"], info.get("pre_flate", 0),
                     info.get("invert", 0), info.get("mask", 0), info.get("k", 0), info.get("black1", 0),
                     info.get("align", 0), info.get("predictor", 0), info.get("indexed", 0), 0)
    e.mu.mem_write(base, ii)
    e.mu.mem_write(base + 0x100, data)
    outp, ohp = base + 0x40, base + 0x44
    e.mu.mem_write(outp, b"\0" * 8)
    # 5th/6th args on the stack: call() sets sp = STK+STK_SZ-0x100
    from emu import STK, STK_SZ
    sp = STK + STK_SZ - 0x100
    e.mu.mem_write(sp, struct.pack("<III", max_bytes, outp, ohp))     # args 5..7: max_bytes, out, oh
    rc = e.call(FN, base, base + 0x100, len(data), ow)
    rc = struct.unpack("<i", struct.pack("<I", rc))[0]
    out, oh = struct.unpack("<II", bytes(e.mu.mem_read(outp, 8)))
    pix = bytes(e.mu.mem_read(out, ow * oh)) if (rc == 0 and out) else None
    leaked = len(e.blocks) - (1 if (rc == 0 and out) else 0)
    return rc, ow, oh, pix, leaked, e.icount

def cmp(name, pix, ref, tol_mean, tol_max=None):
    if pix is None:
        check(name, False, "no output"); return
    d = [abs(a - b) for a, b in zip(pix, ref)]
    mean = sum(d) / len(d); mx = max(d)
    ok = mean <= tol_mean and (tol_max is None or mx <= tol_max) and len(pix) == len(ref)
    check(f"{name} (mean diff {mean:.2f}, max {mx})", ok, (len(pix), len(ref)))

def box_ref(im, ow):
    """the decoder's own box filter (integer buckets) applied to Pillow's decode"""
    sw, sh = im.size
    oh = max(1, (sh * ow + sw // 2) // sw)
    px = list(im.getdata())
    acc = [[0, 0] for _ in range(ow * oh)]
    for y in range(sh):
        oy = y * oh // sh
        for x in range(sw):
            a = acc[oy * ow + x * ow // sw]; a[0] += px[y * sw + x]; a[1] += 1
    return [a[0] // a[1] if a[1] else 255 for a in acc]

def ychan(data):
    im = Image.open(io.BytesIO(data)); im.draft("YCbCr", im.size)
    return list(im.convert("YCbCr").split()[0].getdata()) if im.mode != "L" else list(im.getdata())

def page(w, h, color=False):
    im = Image.new("RGB", (w, h), (250, 248, 240))
    d = ImageDraw.Draw(im)
    for y in range(0, h, 7):
        d.line([(0, y), (w, (y * 3) % h)], fill=((y * 5) % 255, (y * 3) % 255, 120) if color else (y % 200,) * 3)
    try:
        f = ImageFont.truetype(r"C:\Windows\Fonts\frank.ttf", max(12, h // 14))
    except OSError:
        f = ImageFont.load_default()
    d.text((10, h // 3), "בראשית ברא Hello 123", fill=(10, 20, 30), font=f)
    d.ellipse([w // 2, h // 2, w // 2 + w // 4, h // 2 + h // 5], fill=(200, 30, 30) if color else (60, 60, 60))
    return im

# ---------------------------------------------------------------- JPEG
def jpeg(im, **kw):
    b = io.BytesIO(); im.save(b, "JPEG", **kw); return b.getvalue()

g = page(301, 397).convert("L")
jb = jpeg(g, quality=90)
ref = list(Image.open(io.BytesIO(jb)).convert("L").getdata())
rc, w, h, pix, leak, ic = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jb, 301)
check("JPEG grey baseline decodes (rc 0, size kept)", rc == 0 and h == 397, (rc, h))
cmp("JPEG grey 1:1 vs Pillow", pix, ref, 0.6, 3)
check("JPEG: no heap leak", leak == 0, leak)

c = page(333, 251, color=True)
jc = jpeg(c, quality=85, subsampling=2)            # 4:2:0
refc = ychan(jc)
rc, w, h, pix, leak, ic = run(dict(w=333, h=251, filter=IMGF_DCT, ncomp=3), jc, 333)
check("JPEG colour 4:2:0 decodes", rc == 0 and h == 251, (rc, h))
cmp("JPEG colour 4:2:0 luma vs Pillow's Y channel", pix, refc, 0.6, 3)

jc2 = jpeg(c, quality=85, subsampling=0)           # 4:4:4
refc2 = ychan(jc2)
rc, w, h, pix, leak, ic = run(dict(w=333, h=251, filter=IMGF_DCT, ncomp=3), jc2, 333)
cmp("JPEG colour 4:4:4 luma vs Pillow's Y channel", pix, refc2, 0.6, 3)

# restart markers (DRI)
try:
    jr = jpeg(g, quality=80, restart_marker_blocks=3)
except TypeError:
    jr = None
if jr and b"\xff\xdd" in jr:
    refr = list(Image.open(io.BytesIO(jr)).convert("L").getdata())
    rc, w, h, pix, leak, ic = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jr, 301)
    cmp("JPEG with restart markers (DRI)", pix, refr, 0.6, 3)
else:
    print("SKIP restart-marker test (Pillow cannot write DRI)")

# downscaled: full IDCT path (ow*8 > w) and DC-only path (ow*8 <= w)
big = page(1600, 2200).convert("L")
jbig = jpeg(big, quality=75)
dec = Image.open(io.BytesIO(jbig)).convert("L")
rc, w, h, pix, leak, ic = run(dict(w=1600, h=2200, filter=IMGF_DCT, ncomp=1), jbig, 240)
refd = list(dec.resize((240, h), Image.BOX).getdata())
check("JPEG 1600x2200 -> 240 wide (DC-only fast path) size", rc == 0 and h == 330, (rc, h))
cmp("JPEG DC-only downscale vs Pillow box filter", pix, refd, 4.0)
print("   instructions:", ic)
rc, w, h, pix, leak, ic = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jb, 120)
refd2 = box_ref(Image.open(io.BytesIO(jb)).convert("L"), 120)
cmp("JPEG full-IDCT downscale 301->120 vs same box filter on Pillow decode", pix, refd2, 0.6, 3)
rc, w, h, pix, leak, ic = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jb, 602)
refu = list(Image.open(io.BytesIO(jb)).convert("L").resize((602, h), Image.NEAREST).getdata())
cmp("JPEG upscale 2x (zoom on a small image) vs nearest", pix, refu, 2.0)

jp = jpeg(g, quality=80, progressive=True)
rc, *_ = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jp, 240)
check("progressive JPEG -> IMG_ERR_FMT (clear message, no crash)", rc == -1, rc)
rc, *_ = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), jb[:len(jb) // 2], 301)
check("truncated JPEG -> partial page, no crash", rc in (0, -3), rc)
rc, *_ = run(dict(w=301, h=397, filter=IMGF_DCT, ncomp=1), bytes(range(256)) * 20, 301)
check("garbage JPEG data -> error, no crash", rc == -3, rc)
rc, *_ = run(dict(w=301, h=397, filter=IMGF_JBIG2, ncomp=1), b"\0" * 64, 240)
check("JBIG2 -> IMG_ERR_FMT", rc == -1, rc)

# ---------------------------------------------------------------- CCITT
def tiff_strip(im, comp):
    b = io.BytesIO()
    im.save(b, "TIFF", compression=comp, tiffinfo={278: im.size[1]})
    t = b.getvalue()
    bo = "<" if t[:2] == b"II" else ">"
    ifd = struct.unpack(bo + "I", t[4:8])[0]
    n = struct.unpack(bo + "H", t[ifd:ifd + 2])[0]
    tags = {}
    for i in range(n):
        tag, typ, cnt, val = struct.unpack(bo + "HHII", t[ifd + 2 + i * 12: ifd + 14 + i * 12])
        if typ == 3 and cnt == 1:
            val = struct.unpack(bo + "H", t[ifd + 10 + i * 12: ifd + 12 + i * 12])[0]
        tags[tag] = val
    off, cnt = tags[273], tags[279]
    return t[off:off + cnt], tags.get(262, 0), tags.get(292, 0)

bw = page(613, 300).convert("L").point(lambda v: 255 if v > 128 else 0).convert("1")
d = ImageDraw.Draw(bw)
import random
rnd = random.Random(7)
for _ in range(400):                                   # many short runs of all lengths
    x, y = rnd.randrange(613), rnd.randrange(300)
    d.rectangle([x, y, x + rnd.randrange(1, 90), y + rnd.randrange(1, 4)], fill=rnd.randrange(2))
d.rectangle([0, 290, 612, 299], fill=0)                # a full-width black run (makeup codes)
refbw = [255 if v else 0 for v in bw.getdata()]

g4, phot, _ = tiff_strip(bw, "group4")
for blk1 in (0, 1):
    rc, w, h, pix, leak, ic = run(dict(w=613, h=300, cols=613, rows=300, filter=IMGF_CCITT, k=-1, black1=blk1, bpc=1), g4, 613)
    if pix:
        same = sum(1 for a, b2 in zip(pix, refbw) if a == b2) / len(refbw)
        check(f"CCITT G4 (BlackIs1={blk1}) decodes, photometric={phot}: pixel match {same:.4f}",
              rc == 0 and (same == 1.0 or same == 0.0), (rc, same))
    else:
        check(f"CCITT G4 BlackIs1={blk1}", False, rc)
check("CCITT G4: no heap leak", leak == 0, leak)
g3, phot3, opt3 = tiff_strip(bw, "group3")
rc, w, h, pix, leak, ic = run(dict(w=613, h=300, filter=IMGF_CCITT, k=0, bpc=1), g3, 613)
same = (sum(1 for a, b2 in zip(pix, refbw) if a == b2) / len(refbw)) if pix else -1
check(f"CCITT G3 1-D (T4Options={opt3}) decodes: pixel match {same:.4f}", rc == 0 and same in (0.0, 1.0), (rc, same))
rc, w, h, pix, leak, ic = run(dict(w=613, h=300, filter=IMGF_CCITT, k=-1, bpc=1), g4, 240)
check("CCITT G4 scaled to 240 wide", rc == 0 and h == 117, (rc, h))
rc, *_ = run(dict(w=613, h=300, filter=IMGF_CCITT, k=-1, bpc=1), bytes(range(256)) * 4, 240)
check("CCITT garbage -> error or blank, no crash", rc in (0, -3), rc)

# ---------------------------------------------------------------- Flate / raw
def png_idat(im):
    b = io.BytesIO(); im.save(b, "PNG", optimize=False); p = b.getvalue()
    i, out = 8, b""
    while i < len(p):
        ln, typ = struct.unpack(">I4s", p[i:i + 8])
        if typ == b"IDAT": out += p[i + 8:i + 8 + ln]
        i += 12 + ln
    return out

gp = page(257, 190).convert("L")
z = png_idat(gp)
rc, w, h, pix, leak, ic = run(dict(w=257, h=190, filter=IMGF_RAW, pre_flate=1, bpc=8, ncomp=1, predictor=15), z, 257)
cmp("Flate grey + PNG predictors exact", pix, list(gp.getdata()), 0.0, 0)
cp = page(257, 190, color=True)
z = png_idat(cp)
rc, w, h, pix, leak, ic = run(dict(w=257, h=190, filter=IMGF_RAW, pre_flate=1, bpc=8, ncomp=3, predictor=15), z, 257)
refl = [(r * 77 + gg * 150 + b * 29) >> 8 for r, gg, b in cp.getdata()]
cmp("Flate RGB + predictors -> luminance exact", pix, refl, 0.0, 0)
raw1 = bw.tobytes()                                     # 1 bit, 1 = white
rc, w, h, pix, leak, ic = run(dict(w=613, h=300, filter=IMGF_RAW, pre_flate=1, bpc=1, ncomp=1), zlib.compress(raw1), 613)
cmp("Flate 1-bit image exact", pix, refbw, 0.0, 0)
rc, w, h, pix, leak, ic = run(dict(w=613, h=300, filter=IMGF_RAW, pre_flate=1, bpc=1, ncomp=1, mask=1), zlib.compress(raw1), 613)
cmp("1-bit /ImageMask (0 = painted)", pix, refbw, 0.0, 0)
rc, w, h, pix, leak, ic = run(dict(w=613, h=300, filter=IMGF_RAW, pre_flate=1, bpc=1, ncomp=1, invert=1), zlib.compress(raw1), 613)
cmp("/Decode [1 0] inverts", pix, [255 - v for v in refbw], 0.0, 0)
rc, *_ = run(dict(w=20000, h=20000, filter=IMGF_RAW, pre_flate=1, bpc=8, ncomp=1), zlib.compress(b"\0" * 100), 240)
check("huge raw image -> IMG_ERR_BIG (memory limit), no crash", rc == -4, rc)

print(f"RESULT {sum(results)}/{len(results)} passed")
