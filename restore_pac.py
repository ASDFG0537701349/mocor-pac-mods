"""Restore base v20 PAC from pac_base/v20_base.pac.xz into ~/Downloads/."""
import hashlib, lzma, os

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "pac_base", "v20_base.pac.xz")
DL = os.path.join(os.path.expanduser("~"), "Downloads")
DST = os.path.join(DL, "TEST_6_holybooks_plus_epub_v20_browser_data.pac")
EXPECTED_SHA = "9f652b70bfb382655e67a6399fa68b1221a5d133ee5d835cb869b02913745cca"

os.makedirs(DL, exist_ok=True)
data = lzma.decompress(open(SRC, "rb").read())
sha = hashlib.sha256(data).hexdigest()
if sha != EXPECTED_SHA:
    raise SystemExit(f"SHA mismatch: {sha} != {EXPECTED_SHA}")
open(DST, "wb").write(data)
print(f"Restored {DST} ({len(data)} bytes, sha256 OK)")
