# EPUB_REPAIR_REPORT — קורא EPUB (Unisoc UMS9117 / MOCOR_20A)

> הערה: הקושחה היא **MOCOR RTOS** (טלפון מקשים 240x320), לא Android. האפליקציה היא קוד Thumb-2 מקורי במערה `0x88EC0100` בתוך `UserImg` (EXEC_USER_IMAGE.bin), לא APK. אין ADB/Logcat. האבחון בוצע סטטית ובאמולציית Unicorn מול ה-UserImg האמיתי מתוך ה-PAC.

## 1. סיבת הקריסה (מוכחת)

`SCI_ALLOCA` (`0x880A1D3C`) ו-`SCI_FREE` (`0x880A1D4C`) בקושחה הם **veneers במצב ARM** (`ldr pc,[pc,#-4]` → `0x810E35A9` / `0x810E3707`).
האפליקציה קראה להם עם ביט Thumb (`0x880A1D3D` / `0x880A1D4D`, מתוך `mocor_api.h` וה-Skill). `blx` לכתובת אי-זוגית מריץ את הוראת ה-ARM כ-Thumb → **Undefined Instruction → abort/אתחול**.

הקריאה הראשונה ב-`EpubReader_Open()` היא `os_alloc()` — לכן הקריסה מיידית בלחיצה על "קורא EPUB" בתפריט.

הוכחות:
- אפליקציית ספרי קודש (שעובדת) קוראת לאותן פונקציות עם `0x880A1D3C` / `0x880A1D4C` (literal pool ב-`0x88F75D24`, `0x88F75D34`).
- `capstone`: הבייטים ב-`0x880A1D3C` לא ניתנים לפענוח כ-Thumb; כ-ARM = `ldr pc,[pc,#-4]`.
- כל 26 כתובות ה-API האחרות נבדקו — תקינות (פונקציות Thumb אמיתיות).
- אמולציה של ה-PAC המקורי: `Invalid instruction at PC=0x880a1d3c mode=THUMB` מיד ב-MenuHook.
- מדוע ה-`test_unicorn.py` המקורי "עבר": הוא שם stub על הכתובת `0x880A1D3C` בלי לבדוק מצב מעבד, ויירט את הקריאה לפני שההוראה השגויה רצה.

## 2. קבצים ששונו (לכל אחד גיבוי `*.bak_before_allocfix`)

| קובץ | שינוי |
|---|---|
| `Downloads\TEST_6_holybooks_plus_epub_FIXED.pac` | **קובץ חדש**. המקורי לא שונה (+ גיבוי `TEST_6_holybooks_plus_epub.pac.bak_before_allocfix`) |
| `...\scratch\epub_reader\mocor_api.h` | `FN_SCI_ALLOCA`=`0x880A1D3C`, `FN_SCI_FREE`=`0x880A1D4C` |
| `~\.gemini\config\skills\unisoc-mocor-modding\resources\mocor_api.h` | אותו תיקון |
| `...\unisoc-mocor-modding\references\firmware_map.md` | כתובות מתוקנות + אזהרת ARM veneer |
| `...\unisoc-mocor-modding\SKILL.md` | כלל אימות: stubs על כתובת היעד האמיתית; זיהוי veneer `04 F0 1F E5` |

## 3. מה תוקן בדיוק ב-PAC

4 מילים ב-literal pools של האפליקציה + CRC (סה"כ 6 בייטים שונים):

| VA | לפני | אחרי |
|---|---|---|
| `0x88EC0A18` | `0x880A1D3D` | `0x880A1D3C` |
| `0x88EC1FD8` | `0x880A1D3D` | `0x880A1D3C` |
| `0x88EC0A2C` | `0x880A1D4D` | `0x880A1D4C` |
| `0x88EC1FE8` | `0x880A1D4D` | `0x880A1D4C` |

CRC1 `0xAC00` OK, CRC2 `0x48D9` OK (`pac_tool.py info`). גודל הקובץ ומחיצות זהים. שום רכיב מערכת אחר, hook, תפריט או מחיצה לא שונו.

## 4. תוצאות בדיקות

| בדיקה | תוצאה | אופן |
|---|---|---|
| PAC מקורי — הפעלה | **קורס** ב-`0x880A1D3C` (Thumb) | אמולציה (שחזור הבאג) |
| פתיחת האפליקציה מהתפריט (`0x000B0B00`) | ✅ חלון נוצר | אמולציה |
| `MSG_OPEN_WINDOW` / מסך ראשון | ✅ 15 שורות טקסט צוירו, flush ל-LCD | אמולציה |
| פתיחת קובץ EPUB (ZIP+inflate+XHTML) | ✅ ספר בדיקה עברית/אנגלית | אמולציה |
| הצגת טקסט, גלישת שורות, ניקוד מוסתר, מצב לילה | ✅ | אמולציה |
| מעבר פרק (מקש 6) + סימניה (מקש 0) | ✅ "2/2" | אמולציה |
| הגדרות | ✅ | אמולציה |
| סגירה — דליפות זיכרון | ✅ 0 הקצאות פתוחות | אמולציה |
| CRC של ה-PAC | ✅ OK/OK | pac_tool |
| בנייה מחדש מהמקור המתוקן | ✅ זהה בייט-לבייט ל-PAC המתוקן | gcc 14.2 |
| התנגשות Window ID `0x00330077` | ✅ לא מופיע בשום מקום אחר ב-UserImg | סטטי |

הבדיקות נערכו מול קוד הקושחה האמיתי; פונקציות ה-OS (חלונות, LCD, SFS, heap) מדומות על ידי stubs באמולטור.

## 5. מה עדיין לא אומת

- **לא נבדק על מכשיר פיזי.** אין ADB ב-MOCOR, ולא היה מכשיר מחובר. הצלחה במכשיר עדיין לא מאומתת.
- השערות שלא ניתן לבדוק באמולציה (לא נמצאה בהן תקלה): תקינות Window ID `0x00330077` במנהל החלונות האמיתי, גודל מחסנית משימת ה-MMI בזמן פענוח EPUB גדול, והתנהגות `SCI_ALLOCA` כשבקשת ה-ctx גדולה (~9KB).
- להבדיל מספרי קודש, `EpubReader_Open` לא בודק אם החלון כבר פתוח. זה עלול לגרום לפתיחה כפולה, אבל זו לא סיבת הקריסה ולא שיניתי את זה.
- כדאי לתקן בהמשך גם את `test_unicorn.py` המקורי: להעביר את ה-stubs ל-`0x810E35A8` / `0x810E3706`, כמו שנעשה בגרסה ב-scratchpad.

## 6. שילוב בקושחה

השילוב כבר בוצע. את `Downloads\TEST_6_holybooks_plus_epub_FIXED.pac` צורבים ב-ResearchDownload / UpgradeDownload. לפני הצריבה שמרו גיבוי של ה-PAC ושל ה-NV המקוריים.
אם בונים מחדש עם `build_and_patch.py`, `mocor_api.h` כבר מתוקן והפלט יהיה זהה.

## 7. האם נדרשת אריזת PAC מחדש?

לא נדרשת אריזה מלאה. בוצע patch במקום על 4 מילים בתוך `UserImg`, וחושבו מחדש `wCRC1`/`wCRC2`. ה-PAC המתוקן מוכן לצריבה.
