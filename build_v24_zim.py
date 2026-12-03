"""Build v24 from the verified v23 PAC: Tools -> document reader / ZIM reader.

The input PAC is read only. The output is a new file in Downloads.
"""
from pathlib import Path
import hashlib
import os
import shutil
import struct
import subprocess

import build_v21 as base

HERE = Path(__file__).resolve().parent
DL = Path.home() / "Downloads"
SOURCE = DL / "TEST_6_holybooks_plus_epub_v23.pac"
OUTPUT = DL / "TEST_6_holybooks_plus_epub_v24_zim.pac"
EXPECTED_SHA = "c863450bd42de8ed7406608406a4a053ea14d692d72060a268725facefb7e5ae"
BUILD = HERE / "build_v24_zim"
ZIM = HERE / "zim_reader"
REGIONS = {
    ".cave_a": (0x88D9FD20, 0x88DAE000),
    ".cave_b": (0x88EF9E64, 0x88F00400),
    ".cave_c": (0x88F24158, 0x88F29000),
}
MENU_HOOK_PTR = 0x88E6811C
LABEL_HOOK_PTR = 0x88EF40C4
MAIN_SLOT = 0x88D87BF0 + 12 * 40
TOOLS_MENU_ID = 0x000B0F80


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True)


def tool(name):
    path = shutil.which("arm-none-eabi-" + name)
    if not path:
        raise SystemExit("Missing arm-none-eabi-" + name)
    return path


def compile_reader():
    BUILD.mkdir(exist_ok=True)
    gcc, objcopy, nm = tool("gcc"), tool("objcopy"), tool("nm")
    flags = ["-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-Os",
             "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-but-set-variable", "-ffreestanding",
             "-fno-builtin", "-nostdlib", "-DPLATFORM_MOCOR", "-DZIM_ENABLE_ZSTD", "-I", ZIM / "target_include",
             "-I", ZIM / "include", "-I", ZIM / "third_party"]
    names = ["html_text", "kiwix_app", "kiwix_fonts", "split_file", "utf8_hebrew",
             "zim_decompress", "zim_reader"]
    sources = [ZIM / "src" / (name + ".c") for name in names]
    sources += [ZIM / (name + ".c") for name in ("pal_v2000", "tiny_libc", "zim_window", "tools_ui")]
    sources += [ZIM / "third_party" / "zstddeclib.c", ZIM / "entry.S"]
    objects = []
    for src in sources:
        obj = BUILD / (src.stem + ".o")
        run(gcc, *flags, "-c", src, "-o", obj)
        objects.append(obj)
    elf = BUILD / "zim.elf"
    run(gcc, "-mcpu=cortex-a7", "-mthumb", "-nostdlib", "-Wl,--gc-sections",
        "-Wl,--undefined=ZimLabelHook", "-T", ZIM / "linker_v24.ld",
        *objects, "-lgcc", "-o", elf)
    symbols = {}
    for line in subprocess.check_output([nm, "-n", str(elf)], text=True).splitlines():
        parts = line.split()
        if len(parts) == 3:
            symbols[parts[2]] = int(parts[0], 16)
    if symbols.get("ZimMenuHook") != REGIONS[".cave_a"][0] or \
       symbols.get("ZimLabelHook") != REGIONS[".cave_a"][0] + 0x20:
        raise SystemExit("ZIM hook addresses changed")
    blobs = {}
    for section, (start, end) in REGIONS.items():
        path = BUILD / (section[1:] + ".bin")
        run(objcopy, "-O", "binary", "--only-section=" + section, elf, path)
        blob = path.read_bytes()
        if not blob or len(blob) > end - start:
            raise SystemExit(f"{section} overflows its cave: {len(blob)} > {end-start}")
        blobs[section] = blob
        print(f"{section}: {len(blob)} / {end-start} bytes")
    return blobs


def main():
    raw = SOURCE.read_bytes()
    if hashlib.sha256(raw).hexdigest() != EXPECTED_SHA:
        raise SystemExit("Wrong v23 PAC SHA-256; refusing to patch")
    blobs = compile_reader()
    pac = bytearray(raw)
    cnt = base.r32(pac, base.MAIN_COUNT)
    main_slot = 0x88D87BF0 + (cnt - 1) * 40
    if base.r32(pac, MENU_HOOK_PTR) != 0x88EDC001 or \
       base.r32(pac, LABEL_HOOK_PTR) != 0x88EDC021 or \
       cnt not in (11, 12, 13) or \
       base.r32(pac, main_slot) != 0x000B0B00:
        raise SystemExit("v23 menu/hook preconditions failed")
    for section, (start, end) in REGIONS.items():
        lo, hi = base.off(start), base.off(end - 1) + 1
        if any(pac[lo:hi]):
            raise SystemExit(f"{section} is not empty in the input PAC")
        pac[lo:lo + len(blobs[section])] = blobs[section]
    base.w32(pac, MENU_HOOK_PTR, REGIONS[".cave_a"][0] | 1)
    base.w32(pac, LABEL_HOOK_PTR, (REGIONS[".cave_a"][0] + 0x20) | 1)
    base.w32(pac, main_slot, TOOLS_MENU_ID)
    crc1 = base.crc16(pac[:base.CRC_OFF])
    crc2 = base.crc16(pac[base.CRC_OFF + 4:])
    struct.pack_into("<HH", pac, base.CRC_OFF, crc1, crc2)
    OUTPUT.write_bytes(pac)
    print(f"Wrote {OUTPUT}")
    print("SHA-256", hashlib.sha256(pac).hexdigest())
    print(f"CRC1=0x{crc1:04x} CRC2=0x{crc2:04x}")


if __name__ == "__main__":
    main()
