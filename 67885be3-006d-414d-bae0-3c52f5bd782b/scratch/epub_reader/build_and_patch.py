import os
import struct
import subprocess

SCRATCH  = r"C:\Users\משתמש\.gemini\antigravity\brain\67885be3-006d-414d-bae0-3c52f5bd782b\scratch\epub_reader"
GCC_DIR  = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
IN_PAC   = r"c:\Users\משתמש\Downloads\TEST_6_public_vaada_plus_holybooks_final.pac"
OUT_PAC  = r"c:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub.pac"

USER_IMG_PAC_OFF = 966872
USER_IMG_END_OFF = 17739992
USER_IMG_VA_BASE = 0x88000000

def sprd_crc16_table():
    tbl = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if (c & 1) else (c >> 1)
        tbl.append(c)
    return tbl

CRC_TBL = sprd_crc16_table()

def sprd_crc16(buf: bytes) -> int:
    crc = 0
    tbl = CRC_TBL
    for b in buf:
        crc = (crc >> 8) ^ tbl[(crc ^ b) & 0xFF]
    return crc

def main():
    # 1. Compile C & ASM with arm-none-eabi-gcc
    gcc     = os.path.join(GCC_DIR, "arm-none-eabi-gcc.exe")
    objcopy = os.path.join(GCC_DIR, "arm-none-eabi-objcopy.exe")
    nm      = os.path.join(GCC_DIR, "arm-none-eabi-nm.exe")
    elf     = os.path.join(SCRATCH, "epub_reader.elf")
    binf    = os.path.join(SCRATCH, "epub_reader.bin")

    cmd = [
        gcc, "-mcpu=cortex-a7", "-mthumb", "-Os", "-Wall", "-Wextra",
        "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
        "-T", os.path.join(SCRATCH, "linker.ld"),
        os.path.join(SCRATCH, "entry.S"),
        os.path.join(SCRATCH, "util.c"),
        os.path.join(SCRATCH, "inflate.c"),
        os.path.join(SCRATCH, "epub.c"),
        os.path.join(SCRATCH, "epub_ui.c"),
        "-lgcc", "-o", elf,
    ]
    subprocess.check_call(cmd)
    subprocess.check_call([objcopy, "-O", "binary", elf, binf])

    nm_out = subprocess.check_output([nm, elf], text=True)
    syms = {}
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16)

    menu_hook_va    = syms["EpubMenuHook"] | 1
    label_hook_va   = syms["EpubLabelHook"] | 1
    sms_setsig_va   = syms["SmsSetAutoSignatureHook"] & ~1
    sms_sigstat_va  = syms["SmsAutoSigStatusHook"] & ~1

    def encode_thumb_bw(src_va: int, dst_va: int) -> bytes:
        offset = dst_va - (src_va + 4)
        assert -(1 << 24) <= offset < (1 << 24) and (offset & 1) == 0
        imm = offset & 0x01FFFFFF
        S = (imm >> 24) & 1
        I1 = (imm >> 23) & 1
        I2 = (imm >> 22) & 1
        J1 = (~(I1 ^ S)) & 1
        J2 = (~(I2 ^ S)) & 1
        imm10 = (imm >> 12) & 0x3FF
        imm11 = (imm >> 1) & 0x7FF
        hw1 = 0xF000 | (S << 10) | imm10
        hw2 = 0x9000 | (J1 << 13) | (J2 << 11) | imm11
        return struct.pack("<HH", hw1, hw2)

    with open(binf, "rb") as f:
        epb = f.read()
    print(f"Compiled epub_reader.bin: {len(epb)} bytes, EpubMenuHook={menu_hook_va:#x}, EpubLabelHook={label_hook_va:#x}")
    assert len(epb) <= 0x23000, "Binary exceeds cave!"

    # 2. Load original PAC
    with open(IN_PAC, "rb") as f:
        pac = bytearray(f.read())

    # Sanity-check original CRCs
    orig_crc1, orig_crc2 = struct.unpack_from("<HH", pac, 2120)
    assert sprd_crc16(pac[:2120]) == orig_crc1, "Original CRC1 mismatch!"
    assert sprd_crc16(pac[2124:]) == orig_crc2, "Original CRC2 mismatch!"

    def va_to_pac(va: int) -> int:
        off = va - USER_IMG_VA_BASE
        assert 0x200 <= off < (USER_IMG_END_OFF - USER_IMG_PAC_OFF)
        return USER_IMG_PAC_OFF + off

    # 3. Verify cave is all zeros
    cave_pac = va_to_pac(0x88EC0100)
    assert pac[cave_pac : cave_pac + len(epb)] == b"\x00" * len(epb), "Target cave is not empty!"

    # Verify menu slot [10] at 0x88D87D80 is empty and item_count at 0x881404AC is 10
    slot_pac = va_to_pac(0x88D87D80)
    cnt_pac  = va_to_pac(0x881404AC)
    assert pac[slot_pac : slot_pac + 40] == b"\x00" * 40, "Menu slot [10] is not empty!"
    assert struct.unpack_from("<I", pac, cnt_pac)[0] == 10, "Unexpected item_count at 0x881404AC!"

    # Verify hook points
    mhook_pac = va_to_pac(0x88E6811C)
    lhook_pac = va_to_pac(0x88EF40C4)
    setsig_pac  = va_to_pac(0x885EE83E)
    sigstat_pac = va_to_pac(0x885EE7F6)
    assert struct.unpack_from("<I", pac, mhook_pac)[0] == 0x88F75415, "Unexpected menu hook target!"
    assert struct.unpack_from("<I", pac, lhook_pac)[0] == 0x88E59941, "Unexpected label hook target!"
    assert pac[setsig_pac : setsig_pac + 4] == bytes.fromhex("0146df48"), "Unexpected SetAutoSignature bytes!"
    assert pac[sigstat_pac : sigstat_pac + 4] == bytes.fromhex("10b5fff7"), "Unexpected GetAutoSignatureStatus bytes!"

    # 4. Apply patches
    pac[cave_pac : cave_pac + len(epb)] = epb
    pac[setsig_pac : setsig_pac + 4]  = encode_thumb_bw(0x885EE83E, sms_setsig_va)
    pac[sigstat_pac : sigstat_pac + 4] = encode_thumb_bw(0x885EE7F6, sms_sigstat_va)

    menu_item = struct.pack(
        "<10I",
        0x000B0B00,  # menu_id (new EPUB Reader ID)
        0x00000000,  # sub_group_id
        0x40000011,  # icon/style
        0x40000001,  # icon
        0x40000012,  # flag
        0x4000F001,  # custom label text ID -> intercepted by EpubLabelHook
        0, 0, 0, 0,
    )
    pac[slot_pac : slot_pac + 40] = menu_item
    struct.pack_into("<I", pac, cnt_pac, 11)
    struct.pack_into("<I", pac, mhook_pac, menu_hook_va)
    struct.pack_into("<I", pac, lhook_pac, label_hook_va)

    # 5. Recompute PAC CRC1 & CRC2
    new_crc1 = sprd_crc16(pac[:2120])
    new_crc2 = sprd_crc16(pac[2124:])
    struct.pack_into("<HH", pac, 2120, new_crc1, new_crc2)

    with open(OUT_PAC, "wb") as f:
        f.write(pac)

    # 6. Verify written file on disk
    with open(OUT_PAC, "rb") as f:
        out_bytes = f.read()
    assert len(out_bytes) == os.path.getsize(IN_PAC)
    c1, c2 = struct.unpack_from("<HH", out_bytes, 2120)
    assert sprd_crc16(out_bytes[:2120]) == c1
    assert sprd_crc16(out_bytes[2124:]) == c2
    print(f"Wrote {OUT_PAC} ({len(out_bytes):,} bytes)")
    print(f"Verified PAC CRCs: CRC1={c1:#06x}, CRC2={c2:#06x}")

if __name__ == "__main__":
    main()
