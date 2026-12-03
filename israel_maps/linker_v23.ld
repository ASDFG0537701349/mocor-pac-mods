ENTRY(Maps_Entry)
/* v23: maps at 0x88EDD100 (netapps cave grown to 0x1100 for the quick menu). */
MEMORY {
    ROM (rx) : ORIGIN = 0x88EDD100, LENGTH = 0x2F00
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
ASSERT((Maps_Entry & ~1) == 0x88EDD100, "menu hook must be at cave+0x00")
ASSERT((MapsLabelHook & ~1) == 0x88EDD120, "label hook must be at cave+0x20")
ASSERT(SIZEOF(.data) == 0, "no writable globals")
ASSERT(SIZEOF(.bss) == 0, "no writable globals")
