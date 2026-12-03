import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
for pat in (rb"SCI_SOCKET[A-Za-z0-9_]*", rb"sci_socket[a-z_]*", rb"SCI_HTTP[A-Za-z0-9_]*",
            rb"SOCKET_[A-Za-z0-9_]{2,30}", rb"SCI_TCP[A-Za-z0-9_]*", rb"HTTP_Get[A-Za-z0-9_]*"):
    got = sorted({m.group().decode("latin1") for m in re.finditer(pat, d)})
    print(pat, len(got), got[:25])
