import os, sys
from capstone import *
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
BASE = 966872
IMG_VA = 0x88000000
d = open(P, "rb").read()
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

start = int(sys.argv[1], 16)
nins = int(sys.argv[2]) if len(sys.argv) > 2 else 200
off = BASE + (start - IMG_VA)
code = d[off:off + nins * 4]
for i in md.disasm(code, start):
    print("  %08x  %-8s %s" % (i.address, i.mnemonic, i.op_str))
