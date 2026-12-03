# חב״דפדיה בגרסה v24

בתפריט הראשי פותחים **כלים ← חבדפדיה**. מעתיקים את [קובץ חב״דפדיה](https://download.kiwix.org/zim/other/chabadpedia_he_all_maxi_2026-06.zim) לתיקייה `ZIM` בשורש כרטיס הזיכרון, בוחרים את הקובץ ולוחצים 2 לפתיחת העמוד הראשי.

הקושחה הדחוסה נמצאת ב־`pac_base/v24_zim.pac.xz`. אפשר לחלץ אותה באמצעות xz. לבנייה מהמקור משתמשים ב־Arm GNU Toolchain, מריצים `python3 restore_pac.py` ואחר כך `python3 build_v24_zim.py`.

בדיקת האמולטור משתמשת ב־Unicorn 2.1.4 ובקובץ חב״דפדיה מיוני 2026 שבתיקיית Downloads. מריצים `python3 zim_reader/test_v24_emulator.py`. גרסת הניסוי נבדקה באמולטור בלבד. מפענח Zstd משתמש בחלון מוצהר של עד 8 MiB ובמאגר פלט של 2 MiB לכל מקבץ. גרסאות ארכיון אחרות עשויות לחרוג מהמגבלה.

Zstandard 1.5.7 is included under the BSD license in third_party/ZSTD_LICENSE.
