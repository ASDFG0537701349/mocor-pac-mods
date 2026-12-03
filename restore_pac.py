"""Restore base v20 and latest v23 PACs from pac_base/*.xz into ~/Downloads/."""
import hashlib, lzma, os

HERE = os.path.dirname(os.path.abspath(__file__))
DL = os.path.join(os.path.expanduser("~"), "Downloads")
os.makedirs(DL, exist_ok=True)

PACS = [
    ("v24_zim.pac.xz", "TEST_6_holybooks_plus_epub_v24_zim.pac", "b08882db3c944c2c99a5a1d9159ba0bdf4ad793d12cef1c949f7c63762bf1190"),
    ("v20_base.pac.xz", "TEST_6_holybooks_plus_epub_v20_browser_data.pac", "9f652b70bfb382655e67a6399fa68b1221a5d133ee5d835cb869b02913745cca"),
    ("v23_latest.pac.xz", "TEST_6_holybooks_plus_epub_v23.pac", "f2977e40a3554f4bd016fe18733900bf3ac326192a789b3d307ff3ef75c7bc74"),
]

for src_name, dst_name, expected_sha in PACS:
    src = os.path.join(HERE, "pac_base", src_name)
    if not os.path.exists(src):
        continue
    dst = os.path.join(DL, dst_name)
    data = lzma.decompress(open(src, "rb").read())
    sha = hashlib.sha256(data).hexdigest()
    if sha != expected_sha:
        raise SystemExit(f"SHA mismatch for {src_name}: {sha} != {expected_sha}")
    open(dst, "wb").write(data)
    print(f"Restored {dst} ({len(data)} bytes, sha256 OK)")
