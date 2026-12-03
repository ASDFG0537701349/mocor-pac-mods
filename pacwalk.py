import os, struct
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
d = open(P, "rb").read()
print("total", len(d), hex(len(d)))
print("head", d[:64].hex())
# try to walk the file table: first 4 bytes often = offset of table
for probe in (0, 4, 8, 12):
    off = struct.unpack_from("<I", d, probe)[0]
    if 0 < off < len(d):
        print("probe", probe, "->", hex(off), d[off:off+32].hex())
