MEMORY {
    /* Cave after epub_reader (0x88EC0100..0x88EC4800) */
    CAVE (rwx) : ORIGIN = 0x88EC5000, LENGTH = 0x1F000
}

SECTIONS {
    .text 0x88EC5000 : {
        *(.text.hooks)
        *(.text*)
        *(.rodata*)
    } > CAVE

    .data : ALIGN(4) {
        *(.data*)
    } > CAVE

    .bss (NOLOAD) : ALIGN(4) {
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
