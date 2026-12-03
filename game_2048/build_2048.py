import os, struct, subprocess, sys

GCC = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-gcc.exe"
OBJCOPY = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-objcopy.exe"
SIZE = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-size.exe"

BASE_VA = 0x88000000
USERIMG_OFF = 966872
CAVE_VA = 0x88ED2000

def va_to_pac(va):
    return USERIMG_OFF + (va - BASE_VA)

def crc16_sprd(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF

here = os.path.dirname(os.path.abspath(__file__))
elf = os.path.join(here, "game2048.elf")
binf = os.path.join(here, "game2048.bin")

cmd = [
    GCC, "-mcpu=cortex-a7", "-mthumb", "-Os", "-Wall", "-Wextra", "-Werror",
    "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
    "-T", os.path.join(here, "linker.ld"),
    os.path.join(here, "entry.S"),
    os.path.join(here, "game2048.c"),
    "-lgcc", "-o", elf
]
subprocess.check_call(cmd)
subprocess.check_call([OBJCOPY, "-O", "binary", elf, binf])
sz_out = subprocess.check_output([SIZE, elf], text=True)
print(sz_out.strip())

code = open(binf, "rb").read()
print(f"Binary size: {len(code)} bytes")

in_pac = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v5_frank.pac"
out_pac = sys.argv[2] if len(sys.argv) > 2 else r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v5_plus_2048.pac"

pac = bytearray(open(in_pac, "rb").read())

# Verify cave is all 0x00
off_cave = va_to_pac(CAVE_VA)
if any(b != 0 for b in pac[off_cave : off_cave + len(code)]):
    raise RuntimeError("Target cave 0x88ED2000 is not empty!")
pac[off_cave : off_cave + len(code)] = code

# Copy menu slot [10] -> [11] and set menu_id=0x000B0C00, label_id=0x4000F002
slot10 = va_to_pac(0x88D87D80)
slot11 = va_to_pac(0x88D87DA8)
pac[slot11 : slot11 + 40] = pac[slot10 : slot10 + 40]
struct.pack_into("<II", pac, slot11, 0x000B0C00, 0x4000F002)

# Update item_count at 0x881404AC -> 12
struct.pack_into("<I", pac, va_to_pac(0x881404AC), 12)

# Chain menu hook 0x88E6811C -> 0x88ED2001, label hook 0x88EF40C4 -> 0x88ED2021
struct.pack_into("<I", pac, va_to_pac(0x88E6811C), 0x88ED2001)
struct.pack_into("<I", pac, va_to_pac(0x88EF40C4), 0x88ED2021)

# Recompute CRC1 and CRC2
c1 = crc16_sprd(pac[:2120])
c2 = crc16_sprd(pac[2124:])
struct.pack_into("<HH", pac, 2120, c1, c2)

open(out_pac, "wb").write(pac)
print(f"Wrote {out_pac} (CRC1=0x{c1:04x}, CRC2=0x{c2:04x})")
