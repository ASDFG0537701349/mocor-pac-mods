"""Find code that references a given file offset / VA in the PAC UserImg."""
import os, re, struct, sys

P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
BASE = 966872
IMG_VA = 0x88000000
d = open(P, "rb").read()


def va_of(off):
    return IMG_VA + (off - BASE)


def off_of(va):
    return BASE + (va - IMG_VA)


def strings(pat):
    for m in re.finditer(re.escape(pat), d):
        # widen to full string
        s = m.start()
        while s > 0 and 0x20 <= d[s - 1] < 0x7f:
            s -= 1
        e = m.start()
        while e < len(d) and 0x20 <= d[e] < 0x7f:
            e += 1
        yield m.start(), d[s:e].decode("latin1")


def xrefs(va, limit=20):
    """find 4-byte little-endian literals equal to va, plus thumb-addend forms"""
    out = []
    pat = struct.pack("<I", va)
    for m in re.finditer(re.escape(pat), d):
        if BASE <= m.start() < len(d):
            out.append(va_of(m.start()))
    return out


if __name__ == "__main__":
    arg = sys.argv[1]
    if arg.startswith("0x"):
        va = int(arg, 16)
        print("xrefs to VA", hex(va), [hex(x) for x in xrefs(va)])
    else:
        for off, s in strings(arg.encode()):
            print(hex(off), hex(va_of(off)), s)
            print("   xrefs:", [hex(x) for x in xrefs(va_of(off))])
