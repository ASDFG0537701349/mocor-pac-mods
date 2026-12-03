ENTRY(GamesMenuHook)
MEMORY {
    ROM (rx) : ORIGIN = 0x88ED8000, LENGTH = 0xC000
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
