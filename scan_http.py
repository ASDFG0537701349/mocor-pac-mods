import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
print("size", len(d))
for pat in [b"MMIAPICONNECTION", b"MMIAPIHTTP", b"HTTP_", b"http_", b"Socket", b"lwip", b"WAP_"]:
    idx = [m.start() for m in re.finditer(re.escape(pat), d)]
    print(pat, len(idx), [hex(i) for i in idx[:10]])
