#!/usr/bin/env python3
"""Unisoc / Spreadtrum PAC firmware inspection, extraction, string search, and patching tool."""
import argparse
import os
import re
import struct
import sys

PAC_HDR_SIZE = 2124
FILE_ENTRY_SIZE = 2580

def _crc16_table():
    tbl = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if (c & 1) else (c >> 1)
        tbl.append(c)
    return tbl

CRC_TBL = _crc16_table()

def sprd_crc16(buf: bytes) -> int:
    crc = 0
    tbl = CRC_TBL
    for b in buf:
        crc = (crc >> 8) ^ tbl[(crc ^ b) & 0xFF]
    return crc

def parse_pac(data: bytes):
    sz_ver = data[0:48].decode("utf-16le", errors="ignore").split("\x00", 1)[0]
    dw_size, = struct.unpack_from("<I", data, 48)
    prd_name = data[52:564].decode("utf-16le", errors="ignore").split("\x00", 1)[0]
    prd_ver  = data[564:1076].decode("utf-16le", errors="ignore").split("\x00", 1)[0]
    n_files, file_tbl_off = struct.unpack_from("<II", data, 1076)
    magic, crc1, crc2 = struct.unpack_from("<IHH", data, 2116)

    entries = []
    for i in range(n_files):
        off = file_tbl_off + i * FILE_ENTRY_SIZE
        entry = data[off : off + FILE_ENTRY_SIZE]
        esize, = struct.unpack_from("<I", entry, 0)
        fid   = entry[4:516].decode("utf-16le", errors="ignore").split("\x00", 1)[0]
        fname = entry[516:1028].decode("utf-16le", errors="ignore").split("\x00", 1)[0]
        # File_T fields after strings: dwFileSize at +1544?, actual size/offset in dwLoFileSize/dwAddrOffset
        # On this PAC format: offset is at +1552; size is difference to next or stored at +1540? Wait:
        # Check standard Spreadtrum File_T: nFileSize (+1540?), nFileFlag (+1544?), nCheckFlag (+1548?), dwDataOffset (+1552?)
        val_flag, val_chk, val_off = struct.unpack_from("<III", entry, 1544)
        entries.append({
            "index": i,
            "entry_off": off,
            "id": fid,
            "name": fname,
            "flag": val_flag,
            "offset": val_off,
        })

    # Compute exact byte sizes from sorted non-zero offsets
    nz = sorted([(e["offset"], e["index"]) for e in entries if e["offset"] > 0])
    for idx, (off, ei) in enumerate(nz):
        nxt = nz[idx + 1][0] if idx + 1 < len(nz) else len(data)
        entries[ei]["size"] = nxt - off
    for e in entries:
        e.setdefault("size", 0)

    return {
        "version": sz_ver,
        "dw_size": dw_size,
        "prd_name": prd_name,
        "prd_ver": prd_ver,
        "magic": magic,
        "crc1": crc1,
        "crc2": crc2,
        "entries": entries,
    }

def cmd_info(args):
    with open(args.pac, "rb") as f:
        data = f.read()
    info = parse_pac(data)
    c1 = sprd_crc16(data[:2120])
    c2 = sprd_crc16(data[2124:])
    print(f"File: {args.pac} ({len(data):,} bytes, header dwSize={info['dw_size']:,})")
    print(f"Product: {info['prd_name']} | {info['prd_ver']} | Magic={info['magic']:#x}")
    print(f"CRC1: stored={info['crc1']:#06x} calc={c1:#06x} ({'OK' if c1 == info['crc1'] else 'MISMATCH'})")
    print(f"CRC2: stored={info['crc2']:#06x} calc={c2:#06x} ({'OK' if c2 == info['crc2'] else 'MISMATCH'})")
    print("\nPartitions:")
    for e in info["entries"]:
        if e["offset"] > 0:
            print(f"  [{e['index']:2d}] {e['id']:15s} {e['name']:45s} off={e['offset']:10d} size={e['size']:10d}")

def cmd_extract(args):
    with open(args.pac, "rb") as f:
        data = f.read()
    info = parse_pac(data)
    os.makedirs(args.out_dir, exist_ok=True)
    for e in info["entries"]:
        if e["offset"] > 0 and e["size"] > 0:
            out_name = e["name"] or f"{e['id']}.bin"
            out_path = os.path.join(args.out_dir, out_name)
            with open(out_path, "wb") as out:
                out.write(data[e["offset"] : e["offset"] + e["size"]])
            print(f"Extracted {out_name} ({e['size']:,} bytes)")

def cmd_fixcrc(args):
    with open(args.pac, "r+b") as f:
        data = bytearray(f.read())
        c1 = sprd_crc16(data[:2120])
        c2 = sprd_crc16(data[2124:])
        struct.pack_into("<HH", data, 2120, c1, c2)
        f.seek(0)
        f.write(data)
    print(f"Updated CRCs in {args.pac}: CRC1={c1:#06x}, CRC2={c2:#06x}")

def cmd_replace(args):
    with open(args.in_pac, "rb") as f:
        data = f.read()
    with open(args.part_file, "rb") as f:
        new_blob = f.read()
    info = parse_pac(data)
    target = None
    for e in info["entries"]:
        if e["id"].lower() == args.target.lower() or e["name"].lower() == args.target.lower():
            target = e
            break
    if not target or target["offset"] == 0:
        sys.exit(f"Partition {args.target!r} not found or empty.")

    delta = len(new_blob) - target["size"]
    out = bytearray()
    out += data[: target["offset"]]
    out += new_blob
    out += data[target["offset"] + target["size"] :]

    if delta != 0:
        struct.pack_into("<I", out, 48, len(out))
        for e in info["entries"]:
            if e["offset"] > target["offset"]:
                struct.pack_into("<I", out, e["entry_off"] + 1552, e["offset"] + delta)

    c1 = sprd_crc16(out[:2120])
    c2 = sprd_crc16(out[2124:])
    struct.pack_into("<HH", out, 2120, c1, c2)

    with open(args.out_pac, "wb") as f:
        f.write(out)
    print(f"Wrote {args.out_pac} ({len(out):,} bytes, delta={delta:+d}), CRC1={c1:#06x}, CRC2={c2:#06x}")

def cmd_strings(args):
    with open(args.pac, "rb") as f:
        data = f.read()
    q = (args.query or "").lower()
    for m in re.finditer(rb'([^\x00]{3,120})\x00', data):
        try:
            s = m.group(1).decode("utf-8")
        except UnicodeDecodeError:
            continue
        if any("\u0590" <= c <= "\u05FF" for c in s) or (q and q in s.lower()):
            if not q or q in s.lower():
                print(f"UTF8  {m.start():#010x}: {s!r}")

def main():
    p = argparse.ArgumentParser(description="Unisoc/Spreadtrum PAC firmware tool")
    sub = p.add_subparsers(dest="cmd", required=True)

    s1 = sub.add_parser("info")
    s1.add_argument("pac")
    s1.set_defaults(func=cmd_info)

    s2 = sub.add_parser("extract")
    s2.add_argument("pac")
    s2.add_argument("out_dir")
    s2.set_defaults(func=cmd_extract)

    s3 = sub.add_parser("fixcrc")
    s3.add_argument("pac")
    s3.set_defaults(func=cmd_fixcrc)

    s4 = sub.add_parser("replace")
    s4.add_argument("in_pac")
    s4.add_argument("target", help="Partition ID or filename (e.g. UserImg, MMIRes)")
    s4.add_argument("part_file")
    s4.add_argument("out_pac")
    s4.set_defaults(func=cmd_replace)

    s5 = sub.add_parser("strings")
    s5.add_argument("pac")
    s5.add_argument("query", nargs="?", default="")
    s5.set_defaults(func=cmd_strings)

    args = p.parse_args()
    args.func(args)

if __name__ == "__main__":
    main()
