import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
names = set()
for pat in (rb"MMIBRW_[A-Za-z0-9_]{2,50}", rb"MMIBrowser_[A-Za-z0-9_]{2,50}",
            rb"brw_[a-z_]{3,40}", rb"BRW_[A-Za-z0-9_]{3,40}"):
    for m in re.finditer(pat, d):
        names.add(m.group().decode("latin1"))
for n in sorted(names):
    print(n)
print("total", len(names))
