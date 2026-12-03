"""Smoke test the v24 Tools -> ZIM launcher against the patched PAC."""
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "firmware_notes_epub_v2" / "emu2"))
from emu import Emu

PAC = Path.home() / "Downloads" / "TEST_6_holybooks_plus_epub_v24_zim.pac"
ZIM = Path.home() / "Downloads" / "chabadpedia_he_all_maxi_2026-06.zim"

with tempfile.TemporaryDirectory(prefix="zim-v24-") as sim:
    card = Path(sim) / "E" / "ZIM"
    card.mkdir(parents=True)
    assert ZIM.is_file(), f"Missing test archive: {ZIM}"
    (card / ZIM.name).symlink_to(ZIM)
    e = Emu(str(PAC), sim, fast=True, log=lambda *_: None)
    rom = bytes(e.mu.mem_read(0x88000000, 0x01000000))
    e.add_stub(0x88B4ADB4, lambda: e.ret(1))  # CreateWinTimer
    e.add_stub(0x88B4ADF2, lambda: e.ret(0))  # StopTimer
    e.call(0x88D9FD20, 0, 0, 0x000B0F80)
    assert 0x0033007B in e.wins, "Tools window did not open"
    e.wid = 0x0033007B
    labels = e.paint()
    assert any("חבדפדיה" in text for text in labels), labels
    e.key(0x02)  # Down: select ZIM
    e.key(0x16)  # OK
    assert 0x00330081 in e.wins, "ZIM window did not open"
    assert 0x0033007B not in e.wins, "Tools window did not close"
    e.wid = 0x00330081
    labels = e.paint()
    if ZIM.exists():
        assert any("chabadpedia" in text for text in labels), labels
    assert not e.violations, e.violations
    e.key(0x16)
    e.key(0x0C)  # settings (5)
    e.key(0x03)  # 14 -> 12
    e.key(0x03)  # 12 -> 10
    assert any("10px" in line for line in e.paint())
    assert (card / "kiwix_cfg.txt").read_text().split()[0] == "4"
    e.key(0x17)
    e.key(0x09)  # main page
    assert any("ברוכים הבאים" in line for line in e.paint())
    assert any(row["font"] == 10 and "ברוכים" in row["text"] for row in e.texts)
    e.call(0x8836674F, e.wid)
    assert not e.wins and not e.files and not e.blocks
    assert not e.violations
    assert bytes(e.mu.mem_read(0x88000000, len(rom))) == rom, "firmware ROM was modified at runtime"
    print("PASS: Tools opens ZIM and lists Chabadpedia; no emulator violations")
