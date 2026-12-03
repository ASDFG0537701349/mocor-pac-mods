ENTRY(Maps_Entry)
/* v21: maps moved from 0x88EDA000 (8 KB, full) to the former Tools cave. */
MEMORY {
    ROM (rx) : ORIGIN = 0x88EDD000, LENGTH = 0x3000
}
SECTIONS {
    .text : {
        *(.text.entry)
        *(.text*)
        *(.rodata*)
    } > ROM
    .data : { *(.data*) } > ROM
    .bss  : { *(.bss*) *(COMMON) } > ROM
    /DISCARD/ : { *(.ARM.exidx*) *(.comment) *(.note*) }
}
ASSERT((Maps_Entry & ~1) == 0x88EDD000, "menu hook must be at cave+0x00")
ASSERT((MapsLabelHook & ~1) == 0x88EDD020, "label hook must be at cave+0x20")
ASSERT(SIZEOF(.data) == 0, "no writable globals")
ASSERT(SIZEOF(.bss) == 0, "no writable globals")
