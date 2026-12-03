ENTRY(Tools_Entry)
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
