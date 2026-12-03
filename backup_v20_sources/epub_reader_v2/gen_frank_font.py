import os
from PIL import Image, ImageDraw, ImageFont

FONT_PATH = r"C:\Windows\Fonts\frank.ttf"
SIZES = [12, 14, 16, 18, 20, 22, 24, 26, 28, 30]

# Build sorted list of codepoints
CPS = list(range(0x20, 0x7F))
CPS += list(range(0x05D0, 0x05EB))
CPS += [0x05F3, 0x05F4]
CPS += [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026]
CPS = sorted(set(CPS))

out_dir = os.path.dirname(os.path.abspath(__file__))
out_path = os.path.join(out_dir, "frank_font.h")

lines = []
lines.append("#ifndef FRANK_FONT_H")
lines.append("#define FRANK_FONT_H")
lines.append("#include <stdint.h>")
lines.append("")
lines.append("typedef struct {")
lines.append("    uint8_t  w, h;")
lines.append("    int8_t   xoff, yoff;")
lines.append("    uint8_t  adv;")
lines.append("    uint8_t  pad;")
lines.append("    uint16_t data_off;")
lines.append("} frank_glyph_t;")
lines.append("")
lines.append("typedef struct {")
lines.append("    uint8_t px;")
lines.append("    uint8_t ascent;")
lines.append("    const frank_glyph_t *glyphs;")
lines.append("    const uint8_t *bitmap;")
lines.append("} frank_face_t;")
lines.append("")
lines.append(f"#define FRANK_GLYPH_COUNT {len(CPS)}")
lines.append("static const uint16_t frank_cps[FRANK_GLYPH_COUNT] = {")
lines.append("    " + ", ".join(f"0x{cp:04X}" for cp in CPS))
lines.append("};")
lines.append("")

total_bytes = 0
for sz in SIZES:
    font = ImageFont.truetype(FONT_PATH, sz)
    ascent, descent = font.getmetrics()
    glyphs = []
    bitmap = bytearray()
    for cp in CPS:
        ch = chr(cp)
        adv = int(round(font.getlength(ch)))
        if adv < 1:
            adv = max(2, sz // 4)
        bbox = font.getbbox(ch, anchor="ls")
        if bbox is None or cp == 0x20:
            glyphs.append((0, 0, 0, 0, adv, 0))
            continue
        x0, y0, x1, y1 = bbox
        w = max(0, x1 - x0)
        h = max(0, y1 - y0)
        if w == 0 or h == 0:
            glyphs.append((0, 0, 0, 0, adv, 0))
            continue
        img = Image.new("L", (w, h), 0)
        draw = ImageDraw.Draw(img)
        draw.text((-x0, -y0), ch, fill=255, font=font, anchor="ls")
        data_off = len(bitmap)
        stride = (w + 3) // 4
        for yy in range(h):
            for bx in range(stride):
                b = 0
                for p in range(4):
                    xx = bx * 4 + p
                    if xx < w:
                        val = img.getpixel((xx, yy))
                        q = 3 if val >= 192 else (2 if val >= 128 else (1 if val >= 56 else 0))
                        b |= (q << (6 - p * 2))
                bitmap.append(b)
        glyphs.append((w, h, x0, y0 + ascent, adv, data_off))

    total_bytes += len(glyphs) * 8 + len(bitmap)
    lines.append(f"static const frank_glyph_t frank_glyphs_{sz}[FRANK_GLYPH_COUNT] = {{")
    for (w, h, xo, yo, adv, off) in glyphs:
        lines.append(f"    {{ {w}, {h}, {xo}, {yo}, {adv}, 0, {off} }},")
    lines.append("};")
    lines.append(f"static const uint8_t frank_bmp_{sz}[{len(bitmap)}] = {{")
    for i in range(0, len(bitmap), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in bitmap[i:i+16]) + ",")
    lines.append("};")
    lines.append("")

lines.append(f"#define FRANK_FACE_COUNT {len(SIZES)}")
lines.append("static const frank_face_t frank_faces[FRANK_FACE_COUNT] = {")
for sz in SIZES:
    font = ImageFont.truetype(FONT_PATH, sz)
    ascent, _ = font.getmetrics()
    lines.append(f"    {{ {sz}, {ascent}, frank_glyphs_{sz}, frank_bmp_{sz} }},")
lines.append("};")
lines.append("#endif")

with open(out_path, "w", encoding="utf-8") as f:
    f.write("\n".join(lines))

print(f"Generated {out_path}: {len(SIZES)} sizes, {len(CPS)} glyphs/size, ~{total_bytes} bytes")
