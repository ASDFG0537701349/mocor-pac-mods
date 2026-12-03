r"""Build a synthetic ~1 MB EPUB that reproduces the on-device open crash path:
 - variable / odd-length file names (central-directory records land on unaligned offsets)
 - a ~900 KB incompressible image (stored) + a heavy Hebrew XHTML chapter (~300 KB, deflated)
 - first spine item = the heavy chapter (no cover), NCX TOC
usage: python -I make_crash_book.py <out.epub>"""
import sys, zipfile, os, random
out = sys.argv[1]
random.seed(7)
para = "בראשית ברא אלוהים את השמים ואת הארץ. והארץ הייתה תוהו ובוהו, וחושך על פני תהום. "
def chapter(n, reps):
    body = "".join(f"<p>{para * 3} ({i})</p>\n" for i in range(reps))
    return (f'<?xml version="1.0" encoding="utf-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml"><head><title>פרק {n}</title>'
            f'<style>p{{margin:0}}</style></head><body><h1>פרק {n}</h1>\n<img src="../Images/pic_a.jpg" alt="תמונה גדולה"/>\n{body}</body></html>')
z = zipfile.ZipFile(out, "w")
z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip", compress_type=zipfile.ZIP_STORED)
z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>', compress_type=zipfile.ZIP_DEFLATED)
chs = [("Text/ch_1.xhtml", 700), ("Text/chap_002.xhtml", 60), ("Text/c3.xhtml", 60)]
man = "".join(f'<item id="c{i}" href="{h}" media-type="application/xhtml+xml"/>' for i, (h, _) in enumerate(chs))
man += '<item id="img" href="Images/pic_a.jpg" media-type="image/jpeg"/><item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
spine = "".join(f'<itemref idref="c{i}"/>' for i in range(len(chs)))
z.writestr("OEBPS/content.opf", f'<?xml version="1.0" encoding="utf-8"?><package xmlns="http://www.idpf.org/2007/opf" version="2.0"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>ספר בדיקת קריסה 1MB</dc:title></metadata><manifest>{man}</manifest><spine toc="ncx">{spine}</spine></package>', compress_type=zipfile.ZIP_DEFLATED)
nav = "".join(f'<navPoint id="n{i}" playOrder="{i+1}"><navLabel><text>פרק {i+1}</text></navLabel><content src="{h}"/></navPoint>' for i, (h, _) in enumerate(chs))
z.writestr("OEBPS/toc.ncx", f'<?xml version="1.0" encoding="utf-8"?><ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1"><navMap>{nav}</navMap></ncx>', compress_type=zipfile.ZIP_DEFLATED)
for i, (h, reps) in enumerate(chs):
    z.writestr("OEBPS/" + h, chapter(i + 1, reps), compress_type=zipfile.ZIP_DEFLATED)
z.writestr("OEBPS/Images/pic_a.jpg", b"\xFF\xD8\xFF\xE0" + os.urandom(1000 * 1024), compress_type=zipfile.ZIP_STORED)
z.close()
print(out, os.path.getsize(out), "bytes")
for zi in zipfile.ZipFile(out).infolist(): print(f"  {zi.filename:32} comp={zi.compress_size:7} size={zi.file_size:7} hdr_off={zi.header_offset}")
