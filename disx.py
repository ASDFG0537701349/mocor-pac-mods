import os, sys, struct
from capstone import *

P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
BASE = 966872
IMG_VA = 0x88000000
d = open(P, "rb").read()

md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md.detail = False


def dis(va, n=24):
    off = BASE + (va - IMG_VA)
    code = d[off:off + n * 4]
    for i in md.disasm(code, va):
        print("  %08x  %-8s %s" % (i.address, i.mnemonic, i.op_str))


for a in [int(x, 16) for x in sys.argv[1:]]:
    print("== %x" % a)
    dis(a)
