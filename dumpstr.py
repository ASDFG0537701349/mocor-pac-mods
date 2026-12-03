import os, re, sys
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
start, end = int(sys.argv[1], 16), int(sys.argv[2], 16)
chunk = d[start:end]
for m in re.finditer(rb"[\x20-\x7e]{5,}", chunk):
    print(hex(start + m.start()), m.group().decode("latin1"))
