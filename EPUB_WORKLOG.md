# EPUB work log (phase 2: file browser crash + reader upgrade)

## Verified firmware facts (TEST_6_holybooks_plus_epub_FIXED.pac, UserImg @ 0x88000000)
SFS function identity verified from the firmware's own trace strings (each SFS fn logs its name):
| addr (thumb) | real function | old mocor_api.h label |
|---|---|---|
| 0x885D4403 | SFS_CreateFile (hooked by Vaada for `d:` paths -> 0x88E31B0C) | CreateFile OK |
| 0x885D45B5 | **SFS_CreateDirectory(path, ovl)** | **CloseFile (WRONG)** |
| 0x885D4E1D | **SFS_CloseFile(h)** | **GetFileSize (WRONG)** |
| 0x885D4E4F | SFS_ReadFile | OK |
| 0x885D4EA7 | SFS_WriteFile | OK |
| 0x885D4F3B | SFS_SetFilePointer | OK |
| 0x885D5007 | **SFS_GetFileSize(h, &size)** | (missing) |
| 0x885D4697 | SFS_DeleteFile (hooked) | OK |
| 0x885D4725 | SFS_DeleteDirectory | - |
| 0x885D48D9 | SFS_RenameFile | - |
| 0x885D5041/5341/537F | FindFirst/FindNext/FindClose | OK |
SFS_FIND_DATA_T (from copy routine 0x8856E352): 0x22C bytes; attr u16 @0x14 (0x10=dir), size u32 @0x18, name wchar[256] @0x1C, short name @0x21C.
Native enumeration pattern: `dir\*`, FindNext returns 0 on success.

MMK (verified by native usage counts):
- 0x8835B4F0 MMK_PostMsg(win, msg, param, size)  — 310 native callers (async)
- 0x8835B432 MMK_SendMsg(win, msg, param)        — 335 callers; native: if(IsFocusWin) SendMsg(win,0xF024,0)
- 0x88365236 MMK_IsFocusWin(win)                  — 298 callers
- 0x88365EE9 is NOT SendMsg (Holy Books calls it with win_id only).
- Holy Books timer: 0x88B4AC67(create, returns u8 id), 0x88B4ADF3(stop id).
GUI: STYLE_Init(style, align, font_px, color) verified; LineBreak writes uint16 outs; font = pixel size (<=200, Vaada mod adjusts).
DrawText hook 0x88E59960 -> filter 0x88E59AFC is disabled (returns 0).

## Old app defects found
1. FN_SFS_CloseFile -> actually SFS_CreateDirectory(handle-as-path) : every close = garbage path FS op.
2. FN_SFS_GetFileSize -> actually SFS_CloseFile : epub_open closes its own file, fsize uninitialised.
3. Browser/paint done synchronously inside key handler, app stack 1160 B before OS calls (+~2 KB DrawText).
4. Emulator (strict, heap-redzone) found no OOB in browser listing itself.
