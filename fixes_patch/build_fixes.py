"""
Build fixes_patch (SMS empty-alert fix, SMS phone-number extraction, BT A2DP 8s cutoff fix)
and patch into TEST_6_holybooks_plus_epub_v16_fixed_all.pac -> TEST_6_holybooks_plus_epub_v17_fixes.pac.
"""
import os
import struct
import subprocess
import sys

TOOLCHAIN = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin"
GCC = os.path.join(TOOLCHAIN, "arm-none-eabi-gcc.exe")
OBJCOPY = os.path.join(TOOLCHAIN, "arm-none-eabi-objcopy.exe")
SIZE = os.path.join(TOOLCHAIN, "arm-none-eabi-size.exe")
NM = os.path.join(TOOLCHAIN, "arm-none-eabi-nm.exe")

BASE_VA = 0x88000000
USERIMG_OFF = 966872
CAVE_VA = 0x88EDD000
CAVE_MAX = 0x6000
CRC_OFF = 2120


def va_to_pac(va):
    return USERIMG_OFF + (va - BASE_VA)


def enc_branch(src, dst, link=True):
    """Encode Thumb-2 BL (link=True) or B.W (link=False) from src to dst."""
    off = dst - (src + 4)
    if not (-(1 << 24) <= off < (1 << 24)) or (off & 1):
        raise RuntimeError(f"Branch out of range: 0x{src:08x} -> 0x{dst:08x}")
    imm = off & 0x1FFFFFF
    S = (imm >> 24) & 1
    I1 = (imm >> 23) & 1
    I2 = (imm >> 22) & 1
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    hw1 = 0xF000 | (S << 10) | ((imm >> 12) & 0x3FF)
    bit14 = 0xD000 if link else 0x9000
    hw2 = bit14 | (J1 << 13) | (J2 << 11) | ((imm >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def crc16_sprd(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xA001) if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF


def patch_checked(pac, va, expected, repl, desc):
    off = va_to_pac(va)
    actual = bytes(pac[off : off + len(expected)])
    if actual != expected:
        raise RuntimeError(
            f"Mismatch at 0x{va:08x} ({desc}): got {actual.hex()}, expected {expected.hex()}"
        )
    if len(repl) != len(expected):
        raise RuntimeError(f"Length mismatch at 0x{va:08x}")
    pac[off : off + len(repl)] = repl
    print(f"  PATCH 0x{va:08x} [{desc}]: {actual.hex()} -> {repl.hex()}")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    elf = os.path.join(here, "fixes.elf")
    binf = os.path.join(here, "fixes.bin")

    cmd = [
        GCC, "-mcpu=cortex-a7", "-mthumb", "-Os", "-Wall", "-Wextra", "-Werror",
        "-ffreestanding", "-fno-builtin", "-nostdlib", "-nostartfiles",
        "-fno-tree-loop-distribute-patterns",
        "-T", os.path.join(here, "linker.ld"),
        os.path.join(here, "entry.S"),
        os.path.join(here, "fixes.c"),
        "-lgcc", "-o", elf,
    ]
    subprocess.check_call(cmd)
    subprocess.check_call([OBJCOPY, "-O", "binary", elf, binf])
    print(subprocess.check_output([SIZE, elf]).decode("utf-8", "replace").strip())

    # Resolve symbol addresses from ELF
    syms = {}
    nm_out = subprocess.check_output([NM, elf]).decode("utf-8", "replace")
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16) & ~1

    required_syms = [
        "SmsOptCheckR2",
        "SmsOptCheckR1",
        "SmsSendWrap1",
        "SmsSendWrap2",
        "SmsAlertHook",
        "SmsCallOrContactHook",
        "BtCheckScoOrA2dp",
    ]
    for s in required_syms:
        if s not in syms:
            raise RuntimeError(f"Missing symbol: {s}")
        print(f"  SYM {s} = 0x{syms[s]:08x}")

    code = open(binf, "rb").read()
    print(f"Binary size: {len(code)} bytes")
    if len(code) > CAVE_MAX:
        raise RuntimeError(f"Cave overflow: {len(code)} > {CAVE_MAX}")

    in_pac = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac"
    out_pac = sys.argv[2] if len(sys.argv) > 2 else r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v19_fixes.pac"

    pac = bytearray(open(in_pac, "rb").read())

    # Check cave zeroed
    off_cave = va_to_pac(CAVE_VA)
    if any(b != 0 for b in pac[off_cave : off_cave + len(code)]):
        raise RuntimeError(f"Cave 0x{CAVE_VA:08x} is not empty!")
    pac[off_cave : off_cave + len(code)] = code
    print(f"  Wrote {len(code)} bytes to cave 0x{CAVE_VA:08x}")

    # 1. BT A2DP audio fixes:
    # 1a. 8-second timeout flag -> 0 (0x88563070: movs r0, #1 -> #0)
    patch_checked(
        pac,
        0x88563070,
        bytes.fromhex("0120"),
        bytes.fromhex("0020"),
        "BT A2DP 8s timeout flag -> 0",
    )
    # 1b. Fix SBC packet memory leak on Avdtp_SendMediaData == 6 (BT_NORESOURCES):
    # 0x885630e8: beq 0x8856315e (39d0) -> beq 0x8856314e (31d0) to free [sp, #0xc]
    patch_checked(
        pac,
        0x885630e8,
        bytes.fromhex("39d0"),
        bytes.fromhex("31d0"),
        "BT A2dpSendData free pkt on BT_NORESOURCES",
    )
    # 1c. Prevent ACL Sniff Mode while A2DP is streaming (match HFP SCO behavior):
    patch_checked(
        pac,
        0x8801694e,
        enc_branch(0x8801694e, 0x880168e0, link=True),
        enc_branch(0x8801694e, syms["BtCheckScoOrA2dp"], link=True),
        "BT sniff_timeout checks A2DP active",
    )
    # 1d. Always allow exit_sniff on L2CAP TX when deviceMode == 2 (SNIFF):
    patch_checked(
        pac,
        0x88016a8c,
        bytes.fromhex("23d9"),
        bytes.fromhex("00bf"),
        "BT reset_sniff_timer exit sniff regardless of min_interval",
    )
    # 1e. Fix HCI_ALLOC [hci_queue+0x18] (bytes_allocated) leak:
    # hci_scan_acl_queues never decrements [r4, #0x18] on TX, so after ~43s (~1MB)
    # HCI_ALLOC hits max_acl_size and returns BT_NORESOURCES (6) forever!
    patch_checked(
        pac,
        0x8856a870,
        bytes.fromhex("8161"),
        bytes.fromhex("00bf"),
        "BT HCI_ALLOC stop leaking [hci_queue+0x18]",
    )

    # 2. SMS false "Message is empty" alert fix:
    patch_checked(
        pac,
        0x88f9d546,
        enc_branch(0x88f9d546, 0x88e36c94, link=True),
        enc_branch(0x88f9d546, syms["SmsSendWrap1"], link=True),
        "SmsSend1 caller A",
    )
    patch_checked(
        pac,
        0x88e3a4aa,
        enc_branch(0x88e3a4aa, 0x88e36c94, link=True),
        enc_branch(0x88e3a4aa, syms["SmsSendWrap1"], link=True),
        "SmsSend1 caller B",
    )
    patch_checked(
        pac,
        0x88e39d0e,
        enc_branch(0x88e39d0e, 0x88ee7aec, link=True),
        enc_branch(0x88e39d0e, syms["SmsSendWrap2"], link=True),
        "SmsSend2 caller A",
    )
    patch_checked(
        pac,
        0x88e3a472,
        enc_branch(0x88e3a472, 0x88ee7aec, link=True),
        enc_branch(0x88e3a472, syms["SmsSendWrap2"], link=True),
        "SmsSend2 caller B",
    )
    patch_checked(
        pac,
        0x88f99e48,
        enc_branch(0x88f99e48, 0x88e2da50, link=False),
        enc_branch(0x88f99e48, syms["SmsAlertHook"], link=False),
        "SmsAlert thunk -> SmsAlertHook",
    )

    # 3. SMS Chat phone number extraction (Call / Save New Contact + Options visibility):
    patch_checked(
        pac,
        0x88e3a108,
        enc_branch(0x88e3a108, 0x88fa21d8, link=False),
        enc_branch(0x88e3a108, syms["SmsCallOrContactHook"], link=False),
        "SmsCallOrContact thunk -> SmsCallOrContactHook",
    )
    patch_checked(
        pac,
        0x88f9dd9c,
        bytes.fromhex("b4f85c21"),
        enc_branch(0x88f9dd9c, syms["SmsOptCheckR2"], link=True),
        "SmsOptions check R2 (0x88f9dd9c)",
    )
    patch_checked(
        pac,
        0x88f9ddc0,
        bytes.fromhex("b4f85c11"),
        enc_branch(0x88f9ddc0, syms["SmsOptCheckR1"], link=True),
        "SmsOptions check R1 (0x88f9ddc0)",
    )
    patch_checked(
        pac,
        0x88f9ddd4,
        bytes.fromhex("b4f85c11"),
        enc_branch(0x88f9ddd4, syms["SmsOptCheckR1"], link=True),
        "SmsOptions check R1 (0x88f9ddd4)",
    )

    # Update PAC CRCs
    crc1 = crc16_sprd(pac[:CRC_OFF])
    crc2 = crc16_sprd(pac[CRC_OFF + 4 :])
    struct.pack_into("<HH", pac, CRC_OFF, crc1, crc2)
    with open(out_pac, "wb") as f:
        f.write(pac)
    print(f"Wrote {out_pac} (CRC1=0x{crc1:04x}, CRC2=0x{crc2:04x})")


if __name__ == "__main__":
    main()
