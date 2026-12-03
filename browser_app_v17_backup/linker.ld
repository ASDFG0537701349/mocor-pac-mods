ENTRY(BrowserMenuHook)

CAVE_ORIGIN = 0x88EDC000;
CAVE_SIZE   = 0x8000;

MEMORY {
    ROM (rx) : ORIGIN = 0x88EDC000, LENGTH = 0x8000
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))        /* hooks must stay first, at fixed offsets */
        *(.text*)
        *(.glue_7) *(.glue_7t) *(.vfp11_veneer) *(.v4_bx)
        *(.rodata*)
        . = ALIGN(4);
    } > ROM

    /* The cave is in the firmware image: there is no RAM for globals and
       no startup code to initialise them. Only const data is allowed. */
    .data : { *(.data*) } > ROM
    .bss  : { *(.bss*) *(COMMON) } > ROM

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}

ASSERT((BrowserMenuHook  & ~1) == CAVE_ORIGIN + 0x00, "BrowserMenuHook must be at cave+0x00")
ASSERT((BrowserLabelHook & ~1) == CAVE_ORIGIN + 0x20, "BrowserLabelHook must be at cave+0x20")
ASSERT(SIZEOF(.data) == 0, "Writable globals (.data) are not supported - make them const or put them in browser_t")
ASSERT(SIZEOF(.bss)  == 0, "Writable globals (.bss) are not supported - make them const or put them in browser_t")
ASSERT(SIZEOF(.text) <= CAVE_SIZE, "Code does not fit in the cave")
