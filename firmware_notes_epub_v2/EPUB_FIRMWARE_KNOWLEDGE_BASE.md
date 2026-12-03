# EPUB Reader — Firmware Knowledge Base (MOCOR / UMS9117)

Last updated: 2026-12-01 (v4 aligned). Source of truth for continuing work on the EPUB reader inside the user's kosher keypad-phone firmware.
Related files: `C:\Users\משתמש\Desktop\PAC\EPUB_REPAIR_REPORT.md` (phase 1), `C:\Users\משתמש\Desktop\PAC\EPUB_WORKLOG.md` (phase 2 raw evidence).

> **Status (read first, 2026-12-01, v4):** current build = **`Downloads\TEST_6_holybooks_plus_epub_v4_aligned.pac`** (CRC1=0xAC00, CRC2=0xF815, both verified by pac_tool). **Root cause of the EPUB open/import reboot found (§7): ARM alignment fault.** The kernel enables alignment checking (SCTLR.A=1, MMU init at 0x814CC6A0), and gcc compiled `rd32()` in epub.c to a single `ldr` on arbitrary ZIP offsets → data abort → reboot on every real EPUB at open step 1 (EOCD/central-directory scan). Unicorn does not model SCTLR.A, so emu2 never saw it; `emu.py` now enforces alignment on every app load/store. Fix: `-mno-unaligned-access` + build-time assert that rd16/rd32 are byte loads. v3 hardening (small heap blocks, open-stage diagnosis, crash-loop guard) is kept. **Not yet verified on the device.**

---

## 1. Target and architecture

| Item | Value |
|---|---|
| Device / OS | Unisoc **UMS9117**, **MOCOR_20A_MP_W20.46.4** RTOS (feature phone, **not Android**: no APK, no ADB, no logcat) |
| Screen | 240×320; OS status bar y=0..17 (`STATUS_H=18`), never draw there |
| CPU / ISA | Cortex-A7, app code is **ARM Thumb-2** |
| Toolchain | `C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin` (gcc 14.2) |
| Flags | `-mcpu=cortex-a7 -mthumb -mno-unaligned-access -Os -Wall -Wextra -Werror -ffreestanding -fno-builtin -nostdlib -nostartfiles -T linker.ld ... -lgcc` |
| Base PAC | `Downloads\TEST_6_holybooks_plus_epub_FIXED.pac` (phase-1 fix of `TEST_6_holybooks_plus_epub.pac`) |
| Current output | `Downloads\TEST_6_holybooks_plus_epub_v4_aligned.pac` (v4, §7). Older: `..._v3_opensafe.pac` (crashes: alignment) / `..._v2.pac` / `..._v2_lowmem.pac` / `..._v2.pac.prev` |
| PAC layout | header 2124 B; `wCRC1` @2120 = CRC16(0xA001, init 0) over `pac[0:2120]`; `wCRC2` @2122 over `pac[2124:]` |
| UserImg | `EXEC_USER_IMAGE.bin`, PAC offset 966872..17739992, **VA = 0x88000000 + (pac_off − 966872)**, starts with a 0x200 DHTB header |
| App cave | code at **0x88EC0100**; free zero area up to **0x88EE4000** (~143 KB). v2 `.text` = 0x6EAC (~28 KB) |
| No writable sections | `.data`/`.bss` **must be empty** (build_v2.py asserts this). All mutable state lives in the heap context `app_t` |
| Original skill | `C:\Users\משתמש\.gemini\config\skills\unisoc-mocor-modding\` (pac_tool.py, mocor_api.h, firmware_map.md) — **its SFS table had errors; see §2** |

### Project files: `C:\Users\משתמש\Desktop\PAC\epub_reader_v2\`
| File | Role |
|---|---|
| `entry.S` | `EpubMenuHook` (menu_id 0x000B0B00 → `EpubReader_Open`) and `EpubLabelHook` (label 0x4000F001 → `EpubLabel_Fill`); tail-jumps to the original chain. **Must stay first in .text** (hooks at cave start) |
| `linker.ld` | `.text` at 0x88EC0100 (hooks first) |
| `mocor_api.h` | **verified** firmware API table (v2) |
| `util.c/.h` | freestanding string/mem helpers + SMS signature hooks (`SmsSetAutoSignatureHook`, `SmsAutoSigStatusHook`, which belong to an earlier mod and must be kept) |
| `inflate.c/.h` | raw DEFLATE (tinf-style); state on the heap; returns partial output on −2 (output full) |
| `epub.c/.h` | EPUB engine: ZIP, container.xml, OPF spine, NCX + EPUB3 nav TOC, XHTML→text, pagination |
| `epub_ui.c` | UI, browser, reader, menus, settings, persistence, window procedure |
| `build_v2.py` | build + patch into a **new** PAC (never modifies its input) |
| `build\` | `epub_reader_v2.elf/.bin` |

### Test tools (copied here: `firmware_notes_epub_v2\emu2\`; originals in the session scratchpad, which is temporary)
| File | Role |
|---|---|
| `emu.py` | strict Unicorn harness: runs app code **exactly as stored in the PAC**; ARM veneers execute for real; stubs for every OS API; host dirs `<sim>/D`, `<sim>/E` emulate drives; heap **redzones** (32 B, 0xFD) checked after every message and at free; freed memory poisoned 0xDD; double/invalid free detection; stack depth at each OS call; `fast=True` = instruction counting only |
| `t_v2.py` | 75 scenario checks (browser, folders, back, valid/damaged EPUBs, Hebrew/English, scrolling, paging, chapters, fonts, bookmarks, TOC, settings, go-to-%, resume, power-loss, crash-loop guard, no SD, leaks). Run: `python -I t_v2.py <pac>`, log → `t_v2.log` |
| `make_books.py` | builds `simB` test library (Hebrew EPUB2 + NCX + nikud, English EPUB3 nav-only + table + image + stored chapter, Big.epub with a >512 KB chapter, 7 damaged files, D: phone book) |
| `bench.py` | instruction-count benchmark (opening Big.epub: 67 M app instructions + 12,357 LineBreak calls; page turn 0.33 M) |
| `iso2.py` | isolated Unicorn reproduction used to prove the Unicorn IT-block bug |
| `t_real.py` | opens real EPUBs through the UI; prints stack, heap peak, leaks, largest block (§6) |
| `t_old_browser.py` | stack/heap check of the old (phase-1) browser |
| `t_v2_last_run.log` | log of the last 75/75 run |
| Unicorn | **2.1.4** (Python 3.13), capstone for disassembly |

Note: the harness hard-codes `app_t` offsets (sel=0xE68, scroll=0xE6C). Update `OFF_SEL`/`OFF_SCROLL` in `t_v2.py` if fields before them change.

---

## 2. Firmware addresses and reference points

### 2.1 Hooks and patch sites (written by build_v2.py)
| Address | What | Value written |
|---|---|---|
| 0x88E6811C | menu launch-hook pointer slot | `EpubMenuHook|1` = **0x88EC0101** (chain → tail 0x88F75415 = Holy Books hook) |
| 0x88EF40C4 | label-text hook pointer slot | `EpubLabelHook|1` = **0x88EC0121** (tail 0x88E59941) |
| 0x885EE83E | B.W site → `SmsSetAutoSignatureHook` | currently 0x88EC0576 |
| 0x885EE7F6 | B.W site → `SmsAutoSigStatusHook` | currently 0x88EC05BC |
| 0x88D87D80 | Main-menu slot [10] (40 B): menu_id 0x000B0B00, label 0x4000F001 | from phase 0 |
| 0x881404AC | Main-menu `item_count` = 11 | from phase 0 |
SMS hook addresses change with every rebuild; build_v2.py decodes the old B.W, checks it points into the old app, and re-encodes it.
Launch chain: `0x88EBEC48 → 0x88F0D601 → 0x88E68101 → [0x88E6811C] → 0x88EC0101 → 0x88F75415`.

### 2.2 Verified APIs (`mocor_api.h` v2)
**Memory (ARM veneers `ldr pc,[pc,#-4]`: call with an EVEN address, no Thumb bit):**
- `SCI_ALLOCA(size,file,line)` = **0x880A1D3C** (→ 0x810E35A9). `SCI_FREE(ptr,file,line)` = **0x880A1D4C** (→ 0x810E3707)
- Phase-1 crash was calling 0x880A1D3D/0x880A1D4D (Thumb bit) → undefined instruction.

**SFS (identified by each function's own trace string):**
| Addr | Function |
|---|---|
| 0x885D4403 | SFS_CreateFile(path, mode, share, attr) — hooked by the kosher (Vaada) mod at 0x88E31B0C, which only diverts a table of special `D:\` files (SMS mod data) |
| **0x885D4E1D** | **SFS_CloseFile(h)** (the old header called this "GetFileSize") |
| **0x885D45B5** | **SFS_CreateDirectory(path, ovl)** (the old header called this "CloseFile") |
| **0x885D5007** | **SFS_GetFileSize(h, &size)** |
| 0x885D4E4F / 0x885D4EA7 | ReadFile / WriteFile (h, buf, len, &n, NULL) |
| 0x885D4F3B | SetFilePointer(h, int64 off, origin) |
| 0x885D4697 | DeleteFile (hooked) · 0x885D4725 DeleteDirectory · 0x885D48D9 RenameFile (args unverified) |
| 0x885D5041 / 0x885D5341 / 0x885D537F | FindFirstFile(pattern, fd) / FindNextFile(h, fd) (0 = ok) / FindClose |
Modes: `0x31` = READ\|OPEN_EXISTING (native usage), `0x22` = WRITE\|CREATE_ALWAYS. Native pattern: `dir\*`.
`SFS_FIND_DATA_T` = **0x22C** bytes: attr u16 @0x14 (0x10 = dir), size u32 @0x18, name wchar[256] @0x1C, short name @0x21C (copy routine 0x8856E352).
Drives: **D: = phone memory, E: = SD card** (both used by native code).

**Windows / messages:**
| Addr | Function | Evidence |
|---|---|---|
| 0x88364011 | MMK_CreateWin(tab, add_data) | Holy Books |
| 0x8836674F | MMK_CloseWin(win) | Holy Books |
| 0x883652D9 | MMK_GetWinAddData(win) | Holy Books winproc |
| **0x8835B4F1** | **MMK_PostMsg(win, msg, param, size)** | 310 native callers, e.g. (0x23, 0xF024, 0, 0) |
| 0x8835B433 | MMK_SendMsg(win, msg, param) | 335 callers |
| **0x88365237** | **MMK_IsFocusWin(win)** | 298 callers |
| ~~0x88365EE9~~ | NOT SendMsg (Holy Books calls it with win_id only) | |
| 0x88B4AC67 / 0x88B4ADF3 | Holy Books timer create(0x3C,0,0)→u8 id / stop(id); message ID unverified, not used | |
Messages: OPEN 0xF021, CLOSE 0xF022, LOSE_FOCUS 0xF023, FULL_PAINT 0xF024, GET_FOCUS 0xF025. Keys: `(msg & 0xFB00)==0xFA00` → 0xFA00|key down, 0xFE00|key repeat/long. KEY_RED 0x18 must return 0.

**GUI:**
- `GUISTR_STYLE_Init(style, align, font_px, color)` = 0x8833C681: writes font@+0, color@+4 (u16), align@+8, 0@+0x18; firmware memsets the style as **0x2C** bytes (we use 48).
- `GUISTR_DrawTextInRect(dev,&disp,&clip,&str,&style,state,-1)` = 0x880B6E97 (entry hooked → 0x88E59960; filter 0x88E59AFC is disabled, returns 0).
- `GUISTR_LineBreak(style,wstr,len,state,max_px,&chars,&px,flag)` = 0x880B7203; **outputs are uint16**.
- Font value = **pixel size** (≤200; the Vaada mod at 0x88584078→0x88E45000 adjusts it by the font-size setting). The device has **a single system typeface**.
- `GUILCD_GetLayerInfo` 0x88B4BD2D, `GetPixelFormat` 0x88090C19 (0/9 = 32bpp, else RGB565), `InvalidateRect(dev, rect by value)` 0x882EC081, `LCD_DEV_MAIN` 0x88F0E68C.
- `MMI_GetLabelTextByLang(0x40000019)` → UI language (first char 0x0590–0x05FF = Hebrew).

### 2.3 Holy Books (working native reference)
- Menu hook 0x88F75414 (id 0x000B0A00) → open 0x88F75CB4: checks if the window is open (0x88364C9B), allocates 0xB8, magic `0x31525353`, `CreateWin(tab 0x88F75D78)`, win id **0x290001**.
- Winproc 0x88F758D9: GetWinAddData + magic check; uses the timer API above.

### 2.4 App data (current build)
- Window id **0x00330077** (unique in UserImg). `APP_MAGIC` 0x32555045 "EPU2".
- `app_t` = **0x1DE8 (7656) B** (heap). Offsets: screen 0x0C, book 0xBAC, top_line 0xE40, **sel 0xE68, scroll 0xE6C**, `req_path` added last.
- `epub_book_t`: chapters ptr @+0x68, chapter_count @+0x6C; `epub_chapter_t` 0x50 B (title @+0x14).
- `settings_t` 0x798 B, `bookrec_t` 0x3E4 B.
- **Stack** (from WinProc entry, last 75/75 run): deepest 1888 B (pure compute in inflate/OPF); at OS calls max **1288 B** (during book open; since reduced by moving OPF scratch to the heap, not re-measured). Old phase-1 browser: 1160 B at FindFirst + ~2.1 KB firmware DrawText (static estimate).
- **Heap** (last run): peak ≈130 KB, allocs = frees (67/67), no leaks; with the lowmem caps the peak is lower.

---

## 3. Working rules and architecture (v2)

1. **Key handler = state only.** Keys change state, set `job`, and call `request_paint()` → `MMK_PostMsg(win, MSG_FULL_PAINT)`. Heavy work (`JOB_SCAN`, `JOB_OPEN`, `JOB_CHAPTER`, `JOB_REPAG`) runs in `on_paint` after drawing a "טוען..." box, at shallow stack. `on_paint` draws only if `MMK_IsFocusWin`. Re-posts after 3 keys if a paint seems lost.
2. **No big stack buffers.** All scratch (`wdraw`, `wline`, `wpath`, `u8a`, `row_l`, `pagebuf`…) is in `app_t`; inflate state, find-data, OPF scratch, line tables are heap-allocated. No static mutable data.
3. **Never touch `app_t` after `MMK_CloseWin`** (`do_exit` returns 1; CLOSE frees ctx). KEY_RED always returns 0 to the OS.
4. **Persistence:** `X:\EPUBdata\` (try D: then E:, `SFS_CreateDirectory` first). Records `settings_{a,b}.dat` and `b<hash8>_{a,b}.dat` (FNV-1a of the case-folded path). Each record = magic + **seq** + data + **FNV CRC**; writes alternate A/B by seq; load picks the newest valid copy across D:/E: × A/B → survives a power cut mid-write. Book record: chapter + byte offset of the top line (font-independent), per-book view, up to 20 bookmarks (chapter, offset, %, 40-byte label). Saved on chapter change, every 8 moves, bookmark/settings change, leaving the reader, LOSE_FOCUS, CLOSE.
5. **Crash-loop guard:** `settings.opening=1` is saved before `epub_open` and cleared after. If it is set at launch, the app does not auto-open the book and shows a notice.
6. **Engine limits (current lowmem build):** chapter **160 KB** uncompressed (was 512 KB; larger chapters are truncated with the toast "הפרק ארוך מאוד והוצג חלקית"), compressed entry ≤256 KB, central dir ≤192 KB, EOCD search 8 KB, OPF ≤96 KB, NCX/nav ≤64 KB, ≤300 manifest items, ≤400 chapters, ≤16000 lines (grows ×2 from clean_len/24+64), browser ≤200 entries / 6000-wchar name pool. All ZIP offsets and sizes are checked against the file size before allocating.
7. **Text:** XHTML → UTF-8 clean text; `\x01` marks headings; `<img>` → `[alt]`/`[תמונה]`; td/th → space; entities decoded. Line breaking uses firmware `GUISTR_LineBreak` with ≤96 code units (vowels hidden) / ≤200 (vowels shown) per measure.
8. **Hebrew/RTL + English:** per-line alignment = first strong char (Hebrew/Arabic → right, Latin/Cyrillic → left; neutral → UI language); headings centred; forced right/left/center option. UI strings bilingual via `T(he,en)`.
9. **Reader keys:** OK/6/Right next page (exactly `lpp` lines), 4/Left previous, Up/Down/2/8 scroll (1/2/3 lines or half page), 1/3 chapter, \*/# font, 0 bookmark, 5 full screen, 7 TOC, 9 bookmarks, LSK menu, RSK home. Browser: # toggles show-all, RSK/\* up.
10. **Views:** fonts 12–30 px, spacing {2,5,9,14}, margins {3,8,14,20}, themes paper/white/sepia/night, status bar full/minimal/hidden, nikud show/hide, keep screen on.

---

## 4. Bugs found

### 4.1 Real firmware/app bugs (fixed)
| # | Bug | Effect | Fix |
|---|---|---|---|
| 1 | SCI_ALLOCA/FREE called with the Thumb bit | phase-1 crash at launch | even addresses |
| 2 | `FN_SFS_CloseFile` = really SFS_CreateDirectory | every close = FS op on a garbage "path" (handle used as a pointer) | 0x885D4E1D |
| 3 | `FN_SFS_GetFileSize` = really SFS_CloseFile | epub_open closed its own file; size uninitialised | 0x885D5007 |
| 4 | Old browser: scan + full paint inside the key handler, 1160 B stack before FindFirst | probable cause of the "browser opens → reboot" (not provable without a device log) | PostMsg/FULL_PAINT design + heap buffers |
| 5 | `container.xml`: searching `<rootfile` matched the `<rootfiles>` wrapper | OPF never parsed → no title/TOC, fallback spine | anchor on `full-path` |
| 6 | inflate returned no length on −2 (output full) | oversized chapters failed instead of truncating | always report `dst_pos`; keep partial |
| 7 | **Reading position leaked between books**: `start_open` overwrote `book_path` before `close_book` saved | old book's position saved under the NEW book's record; old position lost | separate `req_path` (requested) vs `book_path` (currently open) |
| 8 | **Page skipping/numbering**: next page = lpp−1 lines | page counter stayed on the same number | page step = `lpp` |
| 9 | Big buffers on stack (OPF parser inlined into epub_open: 1 KB frame; inflate state 1.6 KB) | deep stack at OS calls | `opf_tmp_t` + inflate state on the heap |
| 10 | Fixed 4096-line table | long chapters cut off | dynamic line table |
| 11 | No size sanity on ZIP entries | huge allocation on damaged files | bounds vs file size + caps |
| 12 | ~1 MB EPUB from D: → device reboot (v2, lowmem, v3) | open crashed on the device, emu2 (without alignment checks) saw nothing | **root cause = #15** (§7); lowmem caps and v3 smaller blocks kept as hardening |
| 13 | Open path needed big contiguous blocks: fixed chapter table 400×80 B = **32 KB** + OPF manifest table 300×176 B = **52 KB**, allocated for every book | 95–111 KB peak to open even a small real book; a fragmented MOCOR app heap may fail or assert on a 52 KB block | v3: both tables sized to the book (count `<itemref`/`<item ` first; fallback counts CD entries). Peak at open now 21–48 KB, largest block 8–14 KB |
| 14 | Crash-loop guard cleared `opening` **before** the first reader page was drawn | a crash while drawing the first page (firmware DrawText/LineBreak on book text) was not caught: next launch auto-reopened the same book → reboot loop | v3: `opening` stays 1 (stage 3) until `on_paint` has drawn the reader once; cleared on CLOSE if the book opened fine |
| 15 | **Unaligned word load in `rd32()`** (gcc merged 4 byte loads into one `ldr` because `-mcpu=cortex-a7` defaults to `-munaligned-access`); the firmware runs with **SCTLR.A=1** | **data abort → reboot on opening any EPUB** (EOCD/central-directory records are at arbitrary offsets); all versions v1–v3 | v4: `-mno-unaligned-access`; build_v2.py asserts rd16/rd32 = `ldrb` only; emu.py enforces alignment (§7) |

### 4.2 Emulator-only issues (NOT firmware bugs)
- **Unicorn 2.1.4 ignores SCTLR.A** (alignment checking): setting bit 1 of SCTLR via `UC_ARM_REG_CP_REG` has no effect, unaligned `ldr`/`ldrh` silently succeed. This hid bug #15 through every v2/v3 test. `emu.py` (v4) now decodes each app load/store with capstone inside the existing code-range hook (`align_check=True`, IT-block conditions evaluated from CPSR) and stops with `UNALIGNED ACCESS (data abort on device, SCTLR.A=1)`; OS stubs also check pointer alignment (`chk_ptr`).
- **Unicorn 2.1.4 IT-block bug:** any `UC_HOOK_MEM_WRITE` hook (even on an unrelated range), or a single-address code hook at certain function entries (e.g. `norm_zip_path` 0x88EC0CF4), makes conditional Thumb-2 stores inside an IT block (`strle.w`) mis-execute → fake fault (`segs[i]=0x6`, read of 0x6 in `k_strlen`). Proven with `iso2.py`: same code works with no hook / code-range hook, fails with a write hook. **Rule: no MEM_WRITE hooks; no single-address hooks inside app code.**
- Heap safety therefore uses **redzones** (`RZB`, 32 B of 0xFD before and after each block) instead of write hooks. One early version of `emu.py` never wrote the redzones (a failed text replace) → fake "UNDERFLOW". Fixed: `s_alloc` writes `RZB + 0xA5*size + RZB`.
- The phase-1 harness (`test_unicorn.py`) stubbed 0x880A1D3C regardless of CPU mode and stubbed the wrong SFS addresses → it hid bugs 1–3. Stubs must sit at the **real** entry (veneer target 0x810E35A8/0x810E3706).
- Per-instruction hooks make big chapters take minutes (timeout raised to 900 s). Use `fast=True` for benchmarks.
- Test artifacts fixed in `t_v2.py`: row selection is read from the app's `sel`/`scroll` (text colour detection failed in the night theme); "טוען..." excluded from comparisons; wrapped message checked as joined text.

---

## 5. Procedure before any future change or flash

1. **Read this file**, then `mocor_api.h`. Use only verified addresses; verify any new API by trace strings or native call sites (capstone + BL scan, see EPUB_WORKLOG.md).
2. **Edit code** in `epub_reader_v2\`. Keep `.data/.bss` empty, hooks first, big buffers in the heap, no work in key handlers.
3. **Build:** `python -I build_v2.py [in.pac] [out.pac]` (default in = `_FIXED.pac`, out = `_v2.pac`; the previous out is kept once as `.prev`). The script asserts: `-Werror`, empty .data/.bss, hooks at 0x88EC0100, size < 0x88EE4000, input CRCs OK, hook pointers 0x88EC0101/0x88EC0121, SMS B.W targets inside the old app; then writes code, pointers, SMS B.W, and **CRC1/CRC2**, and re-verifies on disk.
4. **Verify the PAC:** `python -I <skill>\scripts\pac_tool.py info <out.pac>` → `CRC1: OK`, `CRC2: OK`, same partition sizes.
5. **Test:** `python -I make_books.py simB` (once), then `python -I t_v2.py <out.pac>` → expect all PASS, `allocs == frees`, check stack numbers. Add a regression test for every new bug. Big-file speed: `bench.py`.
6. **Back up before flashing**, outside the work folder (e.g. a separate drive/folder): the original PAC(s), and a **full NV / phonebook / SMS backup** (ResearchDownload read-back or the phone's own backup). Never overwrite existing backups.
7. **Flash** with ResearchDownload / UpgradeDownload. On the device test: open the app, browser D:/E:, a small EPUB, a large (1 MB+) EPUB, Hebrew + English, paging, bookmarks, close/reopen (resume), red key during reading.
8. **Record results** (what crashed, at which step: on selection or after "טוען...") here, under §4.

---

## 6. v3 (2026-12-01): open/import crash investigation and fix

**Build:** `python -I build_v2.py Downloads\TEST_6_holybooks_plus_epub_FIXED.pac Downloads\TEST_6_holybooks_plus_epub_v3_opensafe.pac` → `.text` 28,976 B, hooks at 0x88EC0100/0x88EC0120, SMS hooks 0x88EC0576/0x88EC05BC (unchanged), **CRC1=0xAC00 OK, CRC2=0xA314 OK** (pac_tool). `app_t`, `settings_t`, `epub_book_t` sizes unchanged (offsets sel 0xE68/scroll 0xE6C still valid; old settings/book records still load). Sources: live in `PACepub_reader_v2` (now v3); snapshot copy in `firmware_notes_epub_v2epub_reader_v3`; the pre-fix (v2 lowmem) copy is `firmware_notes_epub_v2epub_reader_v2`.

**Real-book emulator test (new `emu2	_real.py <pac> <epub>...`):** copies the books to sim `E:\RNN.epub`, drives the real UI (home → open book → memory card → R → book), clears `EPUBdata` between books, prints stack, OS-call stack, peak heap, allocs/frees, open files, LineBreak calls/units, largest single allocation. `emu.py` now also records `lb_units` and `max_alloc`.

| Book (real, from Telegram Desktop) | v2/lowmem: peak heap / largest block | v3: peak heap / largest block | stack (app / at OS call) | leaks |
|---|---|---|---|---|
| 290 KB, 11 chapters, 145 KB XHTML chapter | 95 KB / 51 KB | **21 KB / 8 KB** | 1408 / 808 B | 26/26 |
| 1062 KB, stored (method 0), 74 chapters | 111 KB / 51 KB | **48 KB / 14 KB** | 1408 / 808 B | 19/19 |
| 792 KB, 250 KB XHTML chapter (The Hitman) | 105 KB / 51 KB | **28 KB / 11 KB** | 1408 / 808 B | 29/29 |
No faults with either build; opening costs only 1–9 LineBreak calls (the first spine item is usually the cover).

**Ruled out by static checks against native callers (capstone, BL scan):**
- `SFS_SetFilePointer` 0x885D4F3B: 38 native callers pass offset in r2:r3 and origin on the stack, the same as our `int64` prototype. ReadFile (29 callers, 5th arg on stack), GetFileSize (11), CreateFile (20, `movs r1,#0x31; r2=r3=0`, identical to ours), WriteFile (10), CreateDirectory (5) all match.
- `GUISTR_LineBreak` 0x880B7203: stack args = width, &chars(u16), &px(u16), flag; it takes a font mutex and estimates `width/6` chars. Matches our use.
- `SCI_ALLOCA`: 1,557 of 1,847 native callers test the result for NULL, so it most likely returns NULL rather than asserting (still unproven; kernel image base not found).
- `MMIDEFAULT_AllowTurnOffBackLight` 0x885F44EF: both branches call stubs that return 0 (harmless). `MMIDEFAULT_TurnOnBackLight` 0x885F449D has **no direct native BL callers** (identity unverified, but it also runs at launch/GET_FOCUS without problems).
- Real EPUB structure (40 books profiled): CD 1–17 KB, OPF ≤28 KB, NCX ≤42 KB, XHTML chapters ≤250 KB, no ZIP64, no data descriptors, no archive comments. All within the engine limits.

**Conclusion:** no app-level memory or stack fault exists on the open path. The remaining device-only candidates are (1) heap fragmentation/assert on big blocks, now removed; (2) firmware text rendering of real book text on the first page; (3) FS/kosher-mod behaviour when writing `D:\EPUBdata` right before the open. (2) and (3) are now distinguishable on the device:

**On-device diagnosis (v3):** `settings_t.open_stage` (former pad byte) is saved before each step: **1** = before `epub_open` (ZIP/OPF/NCX), **2** = before chapter load + pagination, **3** = before drawing the first page. It is cleared only after the first reader paint. After a reboot, the next launch shows "הספר האחרון לא נפתח בהצלחה ולא ייפתח אוטומטית. שלב: N ...". **Ask the user for N** and record it here:
- 1 → FS/ZIP parsing (or the pre-open `D:\EPUBdata` write): test the same book from E:.
- 2 → chapter inflate/pagination (memory/LineBreak).
- 3 → firmware DrawText of the book text (check characters/fonts on that page).
- No notice after the reboot → the crash was before stage 1 (the settings write itself) or after the first page.

**Regression:** `t_v2.py` on v3 → **75/75 PASS**, max app stack 1408 B, at OS calls 808 B (log: `emu2\t_v2_last_run.log`).

**Device test plan for v3:** full NV backup outside the test folder first (§5.6). Put EPUBs on the **SD card** (`E:\Books`). Open a small book, then a ~1 MB one; note whether it reboots on selection or after "טוען..."; reopen the app and read the step number.

---

## 7. v4 (2026-12-01): root cause of the open/import reboot = ARM alignment fault

**Symptom:** v2, v2_lowmem and v3_opensafe all rebooted the phone when opening/importing an EPUB (~1 MB). emu2 showed no fault in any version.

**Root cause (proven):**
1. **The device enforces alignment.** Kernel image (`EXEC_KERNEL_IMAGE.bin`, PAC partition 18, offset 39031240, 0x200 DHTB header) loads at **VA 0x80A05E00** (= 0x80A05E00 + file offset; found by string-pointer correlation, confirmed by disassembling the SCI_ALLOCA target 0x810E35A8). MMU/cache init at **0x814CC694..0x814CC6B4** does `bic r0,#7; orr r0,#2; ... mcr p15,0,r0,c1,c0,0` → **SCTLR.A = 1**. Helpers to toggle A exist at 0x814CC95C (set) / 0x814CC988 (clear); nothing on our path clears it. With A=1 every unaligned `ldr/str` (4) or `ldrh/strh` (2), and any unaligned `ldrd/strd/ldm/stm`, raises a data abort → MOCOR reset.
2. **Our code made unaligned loads.** `-mcpu=cortex-a7` implies `-munaligned-access`, so gcc merged `rd32()`'s four byte loads into **one `ldr r0,[r0]`** (0x88EC0A90 in v3). `rd32` reads the EOCD record (at `fsize-22-comment` → any alignment) and every central-directory field (records have variable-length names). So **every real EPUB faulted in `epub_open` (step 1)**, in the first `rd32` on the tail buffer. File size and the amount of free memory did not matter.
3. **Why emu2 missed it:** Unicorn 2.1.4 ignores SCTLR.A (tested: setting bit 1 via `UC_ARM_REG_CP_REG` has no effect).

**Allocator facts (kernel disassembly, for future reference):** `SCI_ALLOCA` 0x810E35A8: size+6 → fixed-size pools (table 0x8170003C), fallback ThreadX `tx_byte_allocate` (byte pool 0x8175D308, magic "BYTE" 0x42595445). On failure it **returns NULL, no assert**. `SCI_FREE` 0x810E36CE: checks the header word at `ptr-4` (owner free routine) and **asserts (line 0x42F) if it is wrong** → freeing a bad pointer or a heap underflow write = reboot.

**Emulator reproduction** (`emu2\make_crash_book.py` → `emu2\crashbook\crash_1mb.epub`, 1,031,056 B: odd-length names, 1000 KB stored "image", 308 KB Hebrew first chapter with `<img>`, NCX), `python -I t_real.py <pac> <epubs>`, `emu.py` with `align_check=True`:
| PAC | crash_1mb.epub (synthetic) | real 1062 KB book |
|---|---|---|
| v3_opensafe | `UNALIGNED ACCESS ... pc=0x88ec0a90 'ldr r0, [r0]' ea=0x600084b6` (= device reboot, step 1) | same fault |
| **v4_aligned** | OK: stack 1408 / OS-call 808 B, peak heap 367 KB (largest block 200 KB = clean text of the 160 KB-truncated chapter), 3722 LineBreak calls, 26/26 allocs/frees | OK, peak 48 KB |
v4 also opened 1006–1112 KB and 792 KB real books (Telegram Desktop set) with no faults, no leaks, no open files.

**Fix (v4):** `build_v2.py` adds **`-mno-unaligned-access`** and, after linking, asserts that `rd16`/`rd32` disassemble to `ldrb` only. `rd16`/`rd32` in epub.c carry a comment explaining why. No other source change; `app_t`/settings/book-record layouts unchanged (old records still load). `.text` 29,152 B; hooks 0x88EC0100/0x88EC0120; SMS hooks 0x88EC0576/0x88EC05BC (unchanged).
Build: `python -I build_v2.py Downloads\TEST_6_holybooks_plus_epub_FIXED.pac Downloads\TEST_6_holybooks_plus_epub_v4_aligned.pac` → **CRC1=0xAC00 OK, CRC2=0xF815 OK** (pac_tool).
Exact sources of this PAC: `firmware_notes_epub_v2\epub_reader_v4\` (rebuild verified byte-identical with `cmp`).

**Other checks on the open path (all OK, no change needed):** inflate bounds (src/dst/distance/tree indices all checked); ZIP offsets/sizes checked against the file size; stack 1408 B max app / 808 B at OS calls; heavy images are never decompressed (placeholder `[alt]`/`[תמונה]` only); NULL from alloc is handled everywhere (error message, no crash).

**Parallel edits warning:** while v4 was being built, another process (not a Claude session listed by ListAgents) edited `PAC\epub_reader_v2\epub.c/.h/epub_ui.c` (adds `epub_open(..., cb, ctx)` sub-stages 11–18 = "1.1".."1.8", each persisting settings) and rebuilt `build\`. Those edits are **not** in v4_aligned. If they are kept, rebuild with the v4 `build_v2.py` (it has the alignment flag) and re-run `t_real.py` + `t_v2.py` with `align_check=True`.

**Device test plan for v4:** full NV backup first (§5.6). Flash `..._v4_aligned.pac`. Open a small EPUB, then a ~1 MB one, from E: and from D:. If it still reboots, reopen the app and note the step number shown (§6).

**Regression:** REGRESSION_RESULT

---

## 7. Session updates (2026-12-01 / 2026-12-02): FrankRuehl font, Games Hub, Israel Maps & Menu Builder

- **EPUB Reader (`v6_frank2bpp`):** Stage 1 open works on device. Added 2-bpp anti-aliased **FrankRuehl** (`frank_font.h`, 10 sizes `12–30px`) with `S_TYPEFACE` toggle (System vs FrankRuehl) and adjusted wrap width.
- **`MMK_CreateWin` table format:** Must use `MMI_WIN_TAB_ITEM_T` (`{ 0x0000F001u, win_proc }, { 0x0000F002u, win_id }, { 0x0000F030u, 0 }`). Passing a flat `uint32_t[8]` crashes immediately on launch.
- **`israel.map` (`ILMP`) format:** `4B magic "ILMP"`, `u16be ver (1)`, `u16be nsec (8)`, followed by `nsec` × 9-byte entries (`u8 id`, `u32be off`, `u32be len`). Section `id=8` is the metadata string.
- **Menu visibility (`0x88140478` / `0x88140494`):** Simply adding slot `[11]` to Group A (`0x88140478`) or Group B (`0x88140494`) does **not** make new items appear on the device; the Vaada dynamic menu builder (`0x88E51B28`) controls visibility via `0x88FED500` and `0x88E525B0` (`20`-byte entries `{ group_ptr, menu_id, icon_id, label_id, bitmask }`).
