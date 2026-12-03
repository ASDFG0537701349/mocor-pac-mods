/* Games v22: three caves, all verified zero in v21 and unreferenced by firmware.
 *   G0 0x88ED8000..0x88EDC000  hooks (must stay at +0x00 / +0x20), hub, action, puzzles
 *   G1 0x88ED6200..0x88ED8000  tail of the EPUB cave (EPUB code ends at 0x88ED6148)
 *   G2 0x88EE2500..0x88EE4000  tail of the PDF cave (PDF code ends at 0x88EE243D)  */
ENTRY(GamesMenuHook)
MEMORY {
    G0 (rx) : ORIGIN = 0x88ED8000, LENGTH = 0x4000
    G1 (rx) : ORIGIN = 0x88ED6200, LENGTH = 0x1E00
    G2 (rx) : ORIGIN = 0x88EE2500, LENGTH = 0x1B00
}
SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *hub.o(.text* .rodata*)
        *g_action.o(.text* .rodata*)
        *g_soko.o(.text* .rodata*)
    } > G0
    .text1 : {
        *g_puzzle.o(.text* .rodata*)
        *g_chess.o(.text* .rodata*)
    } > G1
    .text2 : {
        *g_board.o(.text* .rodata*)
        *mcumax_port.o(.text* .rodata*)
        *(.text* .rodata*)
    } > G2
    .data : { *(.data*) } > G0
    .bss  : { *(.bss*) *(COMMON) } > G0
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) }
}
ASSERT(GamesMenuHook == 0x88ED8000, "menu hook must be at cave +0x00")
ASSERT(GamesLabelHook == 0x88ED8020, "label hook must be at cave +0x20")
ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "no writable sections allowed")
