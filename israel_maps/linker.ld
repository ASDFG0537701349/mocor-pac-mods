ENTRY(Maps_Entry)
MEMORY {
    ROM (rx) : ORIGIN = 0x88EDA000, LENGTH = 0xA000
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
