# PAC Firmware Mods — Quick Handoff Guide (UMS9117 / Mocor RTOS 240x320)

Read this file first on a new computer to avoid wasting tokens scanning the repository.

## 1. New Computer Setup (2 Commands)
1. Install Python 3.x + `arm-none-eabi-gcc` (`14.2 rel1` at `C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin`) + `pip install unicorn`.
2. Restore the base `.pac` into `~/Downloads/`:
   ```powershell
   python restore_pac.py
   ```
   Unpacked firmware partitions are also in `67885be3-006d-414d-bae0-3c52f5bd782b/scratch/unpacked/`.
   Skill for this device is in `.gemini/skills/unisoc-mocor-modding/`.

## 2. Active Source Modules & Cave Map (`UserImg`, base VA `0x88000000`, file offset `966872`)
All firmware mods run Thumb-2 (`-mcpu=cortex-a7 -mthumb -mno-unaligned-access -Os -Wall -Wextra -Werror`), **zero `.data`/`.bss`**, and **byte-only unaligned reads** (`SCTLR.A = 1`).

| Module | Source Dir | Cave VA Range | Size Limit | Builder |
|---|---|---|---|---|
| **Universal Document Reader (EPUB/PDF/DOCX/DOC/TXT/RTF/HTML)** | `epub_reader_v2/` | `0x88EC0100..0x88ED8000` (`CAVE`)<br>`0x88EE0000..0x88EE4000` (`PDFC`)<br>`0x88EDA000..0x88EDC000` (`DOCC`) | `98,048` B<br>`16,384` B<br>`8,192` B | `build_v21.py` |
| **Netapps (Dial `#0537701349#` Menu + Search + Data + BT)** | `netapps_app/` | `0x88EDC000..0x88EDD000` (`NET_VA`) | `4,096` B | `build_v21.py` |
| **Israel Maps** | `israel_maps/` | `0x88EDD000..0x88EE0000` (`MAPS_VA`) | `12,288` B | `build_v21.py` |
| **Games Collection (15 games)** | `games_v22/` | `0x88ED8000..0x88EDC000` (`G0`)<br>`0x88ED6200..0x88ED8000` (`G1`)<br>`0x88EE2500..0x88EE4000` (`G2`) | `16,384` B<br>`7,680` B<br>`6,912` B | `build_v22.py` |

> **Important Note on Cave Overlap (`v21` vs `v22`):**
> In `build_v21.py`, the Universal Document Reader grew (`epub.bin` = ~94KB up to `~0x88ED6FF8`, and `doc_formats.c` uses `DOCC` `0x88EDA000..0x88EDC000`). `build_v22.py` (`games_v22`) was originally aligned to the smaller `v21` caves (`G0` `0x88ED8000..0x88EDC000`, `G1` `0x88ED6200..0x88ED8000`). Do not blindly overwrite `DOCC`/`CAVE` without adjusting `games_v22/linker.ld` if combining both into one PAC.

## 3. Current Un-Flashed Code State (Edited in Source Only)
1. **Universal Document Reader (`epub_reader_v2/`)**:
   - `doc_formats.c`, `epub.h`, `epub.c`, `epub_ui.c`, `linker_v21.ld`:
     - Formats: `EPUB`, `PDF`, `DOCX`, `DOC` (OLE2), `TXT` (UTF-8/UTF-16LE/BE/CP1255), `RTF`, `HTML`/`FB2`.
     - Strict format check for `.pdf`/`.epub`/`.docx`/`.rtf` (damaged files return error, never fall back to TXT).
     - File browser `#` cycles 6 format filters; Settings has 4 typefaces (`System`, `FrankRuehl`, `Modern Bold`, `Monospace`) + live font preview; `M_SEARCH`/`SC_SEARCH` multi-tap in-document search.
2. **Games (`games_v22/`)**:
   - `g_action.c`: Tetris `D_UP` hard drop + bonus points, smooth speed curve (`800ms -> 150ms`), `450ms` floor lock delay (`OK/5` rotate with wall kick); Snake integrates settings + levels/ranks; Breakout/Shooter show level/wave.
   - `g_puzzle.c`: 2048 smooth `120ms` (`4x30ms`) tile slide animation + 1-move input queue.
   - `g_chess.c`: `700ms` AI reply delay via `g_kick_ms(a, 700)`.
   - `g_board.c`: 3 new board games (`Connect Four`, `Reversi`, `Checkers`) -> `N_GAMES = 15`.
   - `hub.c`: `SC_SCORES` (`#` category high scores table), `SC_SNAKE_SET` (`0` Snake settings: speed, walls, growth).
3. **Netapps & Menus (`netapps_app/netapps.c`, `build_v21.py`)**:
   - Dialing `#0537701349#` opens a 3-item Quick Menu (`1. Open Browser`, `2. Quick Search`, `3. Mobile Data On/Off`).
   - Quick Search window supports `FrogFind`, `DuckDuckGo Lite`, `Wikipedia Mobile`, `Google` + Hebrew/English/Digits multi-tap and opens Dorado directly via `FN_BROWSER_Entry` (`p[2]=1`, `p[5]=url`).
   - `build_v21.py`: hides Settings #6 (`0xB0F20` Mobile Data, `SET_COUNT 12 -> 11`) and moves Games (`0xB0C00`) to Main Menu slot 0.

## 4. Build & Verify Commands
- Latest `v23` PAC (`TEST_6_holybooks_plus_epub_v23.pac`, see `REPORT_v23.md`): `python build_v23.py`
- Build `v21` PAC: `python build_v21.py`
- Verify `v21` PAC (Unicorn): `python verify_v21.py`
- Compile `games_v22` only: `python -c "import build_v22 as b; print(b.build()[2])"`
