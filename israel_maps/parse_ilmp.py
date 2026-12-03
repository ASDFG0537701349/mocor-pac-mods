import struct, os

MAP_PATH = r"C:\Users\משתמש\Downloads\israel.map"
PAL_PATH = r"c:\Users\משתמש\Desktop\PAC\israel_maps\jar_extracted\pal"

with open(PAL_PATH, "rb") as f:
    pal = f.read()
print(f"pal size: {len(pal)} bytes")

with open(MAP_PATH, "rb") as f:
    magic = f.read(4)
    ver, nsec = struct.unpack(">HH", f.read(4))
    print(f"Magic: {magic}, ver: {ver}, sections: {nsec}")
    for i in range(nsec):
        off, length = struct.unpack(">II", f.read(8))
        print(f"  sec[{i}]: off=0x{off:08x} ({off}), len={length}")
    f.seek(8 + nsec * 8)
    print("After sec table (64 bytes):", f.read(64))
