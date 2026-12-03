import os, sys, zipfile, shutil, random
root = sys.argv[1]
if os.path.exists(root): shutil.rmtree(root)
E = os.path.join(root, "E"); D = os.path.join(root, "D")
for p in ("Books/עברית", "Books/English", "Bad", "Music"):
    os.makedirs(os.path.join(E, p), exist_ok=True)
os.makedirs(os.path.join(D, "Downloads"), exist_ok=True)

CONTAINER = '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>'

def xhtml(title, body, lang="he"):
    return f'<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml" xml:lang="{lang}"><head><title>{title}</title><style>p{{text-indent:1em}}</style></head><body>{body}</body></html>'

def write_epub(path, title, chapters, toc="ncx", stored_chapter=None, lang="he"):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip")
        z.writestr("META-INF/container.xml", CONTAINER, zipfile.ZIP_DEFLATED)
        man = ""; spine = ""
        for i, (ct, body) in enumerate(chapters):
            fn = f"Text/ch{i+1}.xhtml"
            man += f'<item id="c{i+1}" href="{fn}" media-type="application/xhtml+xml"/>'
            spine += f'<itemref idref="c{i+1}"/>'
            comp = zipfile.ZIP_STORED if stored_chapter == i else zipfile.ZIP_DEFLATED
            z.writestr("OEBPS/" + fn, xhtml(ct, body, lang), comp)
        if toc == "ncx":
            man += '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
            nav = "".join(f'<navPoint id="n{i}" playOrder="{i+1}"><navLabel><text>{ct}</text></navLabel><content src="Text/ch{i+1}.xhtml#s"/></navPoint>' for i, (ct, _) in enumerate(chapters))
            z.writestr("OEBPS/toc.ncx", f'<?xml version="1.0"?><ncx><navMap>{nav}</navMap></ncx>', zipfile.ZIP_DEFLATED)
        elif toc == "nav":
            man += '<item id="nav" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/>'
            lis = "".join(f'<li><a href="Text/ch{i+1}.xhtml">{ct}</a></li>' for i, (ct, _) in enumerate(chapters))
            z.writestr("OEBPS/nav.xhtml", f'<html><body><nav epub:type="toc"><ol>{lis}</ol></nav></body></html>', zipfile.ZIP_DEFLATED)
        opf = f'<?xml version="1.0"?><package><metadata><dc:title>{title}</dc:title></metadata><manifest>{man}</manifest><spine toc="ncx">{spine}</spine></package>'
        z.writestr("OEBPS/content.opf", opf, zipfile.ZIP_DEFLATED)

heb_par = "בְּרֵאשִׁית בָּרָא אֱלֹהִים אֵת הַשָּׁמַיִם וְאֵת הָאָרֶץ. וְהָאָרֶץ הָיְתָה תֹהוּ וָבֹהוּ וְחֹשֶׁךְ עַל פְּנֵי תְהוֹם."
heb_plain = "זהו טקסט עברי ארוך לבדיקת גלילה ועימוד במסך קטן של טלפון כשר, עם מילים רבות ושורות רבות."
ch1 = "<h1>פרק ראשון</h1>" + "".join(f"<p>{heb_par} פסקה {i}.</p>" for i in range(12))
ch2 = "<h2>פרק שני &amp; סיום</h2>" + "".join(f"<p>{heb_plain} ({i}) &mdash; English words inside.</p>" for i in range(80))
ch3 = "<h1>פרק שלישי</h1><p>קצר.</p><p><img src='a.jpg' alt='מפה'/></p><p>סוף הספר.</p>"
write_epub(os.path.join(E, "Books/עברית/ספר בדיקה.epub"), "ספר בדיקה &amp; ניסוי", [("פרק ראשון", ch1), ("פרק שני", ch2), ("פרק שלישי", ch3)])

en_par = "The quick brown fox jumps over the lazy dog &ldquo;again&rdquo; and again, testing word wrapping on a small screen."
e1 = "<h1>Chapter One</h1>" + "".join(f"<p>{en_par} Paragraph {i}.</p>" for i in range(30))
e2 = "<h1>Chapter Two</h1><table><tr><td>cell A</td><td>cell B</td></tr></table><p><img src='x.png'/></p>" + "".join(f"<p>{en_par} [{i}]</p>" for i in range(20))
e3 = "<h1>Chapter Three</h1><p>Stored (uncompressed) chapter.</p>"
write_epub(os.path.join(E, "Books/English/English Book.epub"), "An English Book", [("Chapter One", e1), ("Chapter Two", e2), ("Chapter Three", e3)], toc="nav", stored_chapter=2, lang="en")

# huge chapter (> 512 KB) -> truncation path
big = "<h1>Huge</h1>" + "".join(f"<p>{heb_plain} {i}</p>" for i in range(14000))
write_epub(os.path.join(E, "Books/Big.epub"), "Big", [("Huge", big), ("After", "<p>next chapter ok</p>")])

# broken files
good = open(os.path.join(E, "Books/English/English Book.epub"), "rb").read()
open(os.path.join(E, "Bad/truncated.epub"), "wb").write(good[: len(good) // 2])
open(os.path.join(E, "Bad/empty.epub"), "wb").write(b"")
random.seed(1)
open(os.path.join(E, "Bad/random.epub"), "wb").write(bytes(random.getrandbits(8) for _ in range(5000)))
bad = bytearray(good); i = bad.rfind(b"PK\x05\x06"); bad[i + 12:i + 16] = (0x7FFFFFF0).to_bytes(4, "little")
open(os.path.join(E, "Bad/bad_cd.epub"), "wb").write(bad)
# corrupt deflate data inside chapter 1 (archive structure intact)
bad2 = bytearray(good); j = bad2.find(b"OEBPS/Text/ch1.xhtml") + 40
for k in range(j, j + 200): bad2[k] ^= 0x5A
open(os.path.join(E, "Bad/bad_chapter.epub"), "wb").write(bad2)
# zip without container/opf -> fallback spine
with zipfile.ZipFile(os.path.join(E, "Bad/no_opf.epub"), "w") as z:
    z.writestr("a.html", "<html><body><p>Fallback chapter works.</p></body></html>", zipfile.ZIP_DEFLATED)
# zip with no html at all
with zipfile.ZipFile(os.path.join(E, "Bad/no_content.epub"), "w") as z:
    z.writestr("readme.txt", "nothing")

for i in range(40): open(os.path.join(E, "Music", f"song{i:02d}.mp3"), "wb").write(b"x")
open(os.path.join(E, "notes.txt"), "w").write("x")
shutil.copy(os.path.join(E, "Books/English/English Book.epub"), os.path.join(D, "Downloads/phone_book.epub"))
print("books ready")
