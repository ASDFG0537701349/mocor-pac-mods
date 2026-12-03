---
name: unisoc-mocor-modding
description: >-
  Edit, customize, extract, and build native apps, menus, strings, and data files
  (.pac, EXEC_USER_IMAGE.bin, MMIRes, .sfk) for Unisoc UMS9117 / Mocor RTOS feature
  phones (such as the 240x320 kosher keypad phones with Holy Books / התפילון).
  Use this skill whenever the user asks to modify, add, translate, or fix apps,
  menus, settings, or files in a .pac firmware or .sfk package for this device.
---

# Unisoc UMS9117 / Mocor RTOS Phone Modding Skill

This skill provides the exact workflow, memory map, OS APIs, and tooling to inspect, edit, and build native Thumb-2 C apps and firmware patches for Unisoc `UMS9117` (`MOCOR_20A`, 240x320) `.pac` firmware files and `.sfk` book packages.

## Quick Tooling

- **Firmware PAC utility**: [scripts/pac_tool.py](./scripts/pac_tool.py)
  - Inspect partitions & verify CRCs: `python scripts/pac_tool.py info <file.pac>`
  - Extract all partitions: `python scripts/pac_tool.py extract <file.pac> <out_dir>`
  - Search Hebrew/English strings: `python scripts/pac_tool.py strings <file.pac> [query]`
  - Replace a partition & fix CRCs: `python scripts/pac_tool.py replace <in.pac> UserImg <new_userimg.bin> <out.pac>`
  - Recompute PAC `wCRC1`/`wCRC2` after binary edits: `python scripts/pac_tool.py fixcrc <file.pac>`
- **Native C SDK headers**:
  - [resources/mocor_api.h](./resources/mocor_api.h) — Verified Mocor RTOS Thumb API addresses (`SFS_*`, `MMK_*`, `GUISTR_*`, `GUILCD_*`, `SCI_ALLOCA/FREE`, keycodes).
  - [resources/linker.ld](./resources/linker.ld) — Linker script targeting the verified `0x88EC0100` free cave (adjust `ORIGIN` if `epub_reader` or another mod already occupies `0x88EC0100..0x88EC5000`).
- **Detailed Firmware Map & Hooks**: [references/firmware_map.md](./references/firmware_map.md)

## Workflow 1: Inspecting & Modifying Files / Strings in a PAC

1. **Inspect the `.pac` layout and verify CRCs** before making changes:
   ```powershell
   python "<skill_dir>\scripts\pac_tool.py" info "<path\to\firmware.pac>"
   ```
2. **Never blindly overwrite strings in `UserImg` or `MMIRes` with longer strings**; either fit within the existing null-terminated buffer or place the new UTF-16LE string in a free `0x00` cave and intercept its text ID in the `MMI_GetLabelTextByLang` hook chain (see [references/firmware_map.md](./references/firmware_map.md)).
3. **Check free `0x00` caves** before writing new code/data: verify the target range is all `0x00` bytes in the specific `.pac` being edited (e.g., if `0x88EC0100..0x88EC4800` already holds an app, place new code at `0x88EC5000` or `0x88ED0000`).
4. **Always recompute PAC CRCs** (`wCRC1` over `pac[:2120]`, `wCRC2` over `pac[2124:]` using Spreadtrum CRC-16 `0xA001`, init `0`) after any modification, and verify with `pac_tool.py info`.

## Workflow 2: Adding or Updating a Native Thumb-2 C App

1. **Toolchain**: Compile with `arm-none-eabi-gcc` (installed at `C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.2 rel1\bin\arm-none-eabi-gcc.exe`):
   ```powershell
   arm-none-eabi-gcc -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -ffreestanding -fno-builtin -nostdlib -nostartfiles -T linker.ld entry.S app.c -lgcc -o app.elf
   arm-none-eabi-objcopy -O binary app.elf app.bin
   ```
   - Ensure `.data` and `.bss` are zero or explicitly cleared at startup (XIP/ROM code should keep constants `const` in `.rodata` and allocate mutable state on the heap via `SCI_ALLOCA`).
   - Always choose an unused `APP_WIN_ID` (check `UserImg` for collisions first).
2. **Menu & Label Hooking**:
   - Locate an empty 40-byte `MMI_MENU_ITEM_T` slot in the target menu group (for Main Menu `0x88140494`: `item_ptr = 0x88D87BF0`, **`item_count` at `+0x18` = `0x881404AC`**), or relocate the array to a free cave and update both `item_ptr` (`+0x00`) and `item_count` (`+0x18`). Also verify the `menu_id` isn't blocked in the Vaada menu filter table (`0x88FED500`).
   - Chain into the menu launch hook (`0x88E6811C` or the tail pointer of the latest hook in the chain) to match your new `menu_id` and call `YourApp_Open()`.
   - Chain into the label hook (`0x88EF40C4` or the latest tail pointer in `MMI_GetLabelTextByLang`) to return your UTF-16LE Hebrew/English title for your custom `MMI_TEXT_ID_T` (e.g., `0x4000F002`).
3. **UI & Input Rules for Mocor 240x320**:
   - Leave `y = 0..17` (`STATUS_H = 18`) untouched unless intentionally hiding the status bar.
   - Always pass `KEY_RED` (`(msg_id & 0xFF) == 0x18` with `(msg_id & 0xFB00) == 0xFA00`) back to the OS (`return 0;`) so the red hangup/home key works normally.
   - On `MSG_CLOSE_WINDOW` (`0xF022`), re-enable backlight sleep (`FN_MMIDEFAULT_AllowTurnOffBackLight(1)`) and free all heap allocations (`SCI_FREE`).

## Workflow 3: Verification Before Delivering a Patched PAC

1. Run `python "<skill_dir>\scripts\pac_tool.py" info "<out.pac>"` and confirm `CRC1: OK` and `CRC2: OK` and exact expected partition sizes.
2. When adding executable code, test the compiled binary and hook chain in Python's **Unicorn** (`UC_ARCH_ARM, UC_MODE_THUMB`) emulator against the actual patched `EXEC_USER_IMAGE.bin` extracted from `<out.pac>`, verifying:
   - Existing menu items (e.g., `0x000B0A00` Holy Books, `0x000B0B00` EPUB Reader, `0x000B0880` passthrough) still route properly.
   - Heap allocations are balanced (`allocs == frees`) on `MSG_CLOSE_WINDOW`.
   - Stubs must be placed at the REAL function entry (or veneer target), never on an address the CPU might reach in the wrong ARM/Thumb mode — a stub at `0x880A1D3C` hid the `0x880A1D3D` Thumb-bit crash. Check every API: `ldr pc,[pc,#-4]` (`04 F0 1F E5`) = ARM veneer → call with even address.
3. Remind the user to flash with `ResearchDownload` / `UpgradeDownload` and keep a backup of their original `.pac` / NV.

- **Window creation table (`MMK_CreateWin`):** Always use `MMI_WIN_TAB_ITEM_T` (`{ 0xF001, win_proc }, { 0xF002, win_id }, { 0xF030, 0 }`); a flat `uint32_t[]` crashes on launch.
- **Menu visibility:** Adding slots to `0x88140478` / `0x88140494` alone is not enough on Vaada-modded builds; `0x88E51B28` filters/appends items using `0x88FED500` and `0x88E525B0`.
