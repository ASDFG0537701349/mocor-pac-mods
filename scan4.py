import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
for pat in [b"BRW_", b"brw_", b"BRW", b"MMIBRW", b"mmi_brw", b"Wml", b"WML", b"wml"]:
    idx = [m.start() for m in re.finditer(re.escape(pat), d)]
    print(pat, len(idx), [hex(i) for i in idx[:12]])
print("---- strings containing 'rowser' ----")
for m in re.finditer(rb"[\x20-\x7e]{4,}rowser[\x20-\x7e]{0,60}", d):
    print(hex(m.start()), m.group().decode("latin1"))
