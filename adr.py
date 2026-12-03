"""Find Thumb ADR / ADR.W instructions whose target is a given VA."""
import os, re, sys

P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
BASE = 966872
IMG_VA = 0x88000000
d = open(P, "rb").read()
LO, HI = BASE, len(d)


def va_of(off):
    return IMG_VA + (off - BASE)


def scan(target):
    hits = []
    # Thumb-1 ADR: 1010 0 Rd imm8 -> high byte 0xA0..0xA7 (bytes: imm8, A0|Rd)
    for m in re.finditer(rb"[\xa0-\xa7]", d[LO:HI]):
        p = LO + m.start()
        o = p - 1 if (p & 1) else p          # instruction starts at even offset
        if o < LO or o & 1:
            continue
        hi = d[o + 1]
        if hi < 0xA0 or hi > 0xA7:
            continue
        hw = d[o] | (hi << 8)
        rd = (hw >> 8) & 7
        imm = (hw & 0xFF) * 4
        pc = (va_of(o) + 4) & ~3
        if pc + imm == target:
            hits.append(va_of(o))
    # Thumb-2 ADR.W: 11110 i 10 0 1111 Rd imm12 (i=0)
    for m in re.finditer(rb"\x0f\xf2", d[LO:HI]):
        o = LO + m.start()
        if o & 1:
            continue
        hw1 = d[o] | (d[o + 1] << 8)
        hw2 = d[o + 2] | (d[o + 3] << 8)
        rd = (hw2 >> 8) & 0xF
        imm = (((hw1 >> 10) & 1) << 11) | (hw2 & 0x7FF)
        pc = (va_of(o) + 4) & ~3
        if pc + imm == target:
            hits.append(va_of(o))
    return hits


if __name__ == "__main__":
    for a in sys.argv[1:]:
        t = int(a, 16)
        print(hex(t), [hex(x) for x in scan(t)])
