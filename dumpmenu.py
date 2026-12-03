import os, struct
P = os.path.join(os.path.expanduser("~"), "Downloads", "TEST_6_holybooks_plus_epub_v16_fixed_all.pac")
B = 966872
d = open(P, "rb").read()
def off(va): return B + (va - 0x88000000)
cnt = struct.unpack_from("<I", d, off(0x88140490))[0]
print("count", cnt)
for i in range(0, 20):
    s = off(0x88D87BF0 + i * 40)
    mid, a, b, c, e, lab = struct.unpack_from("<IIIIII", d, s)
    print(i, hex(mid), hex(lab), hex(a), hex(b), hex(c), hex(e))
