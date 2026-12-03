MEMORY {
    CAVE (rwx) : ORIGIN = 0x88EDD000, LENGTH = 0x6000
}

SECTIONS {
    .text 0x88EDD000 : {
        *(.text.trampolines)
        *(.text*)
        *(.rodata*)
    } > CAVE

    .data : ALIGN(4) {
        *(.data*)
    } > CAVE

    .bss : ALIGN(4) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    } > CAVE

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
        *(.note*)
    }
}
