import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
for pat in [b"MMIAPIBROWSER", b"BROWSER", b"Browser", b"WAPBRW", b"MMIAPIWAP", b"HTTPCLIENT", b"HTTP_CLIENT", b"MMIAPI"]:
    idx = [m.start() for m in re.finditer(re.escape(pat), d)]
    print(pat, len(idx), [hex(i) for i in idx[:12]])
