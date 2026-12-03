import os, re
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
pat = b"MMIAPICONNECTION"
idx = [m.start() for m in re.finditer(re.escape(pat), d)]
print("occurrences:", [hex(i) for i in idx])
for i in idx:
    lo = max(0, i - 120)
    hi = min(len(d), i + 220)
    chunk = d[lo:hi]
    txt = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
    print(hex(i), txt)
