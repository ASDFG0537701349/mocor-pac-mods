ENTRY(NetMenuHook)

/* The cave ends where the Tools cave (0x88EDD000) begins: 4 KB, not more. */
CAVE_ORIGIN = 0x88EDC000;
CAVE_SIZE   = 0x1000;

MEMORY {
    ROM (rx) : ORIGIN = 0x88EDC000, LENGTH = 0x1000
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text*)
        *(.glue_7) *(.glue_7t) *(.vfp11_veneer) *(.v4_bx)
        *(.rodata*)
        . = ALIGN(4);
    } > ROM
    .data : { *(.data*) } > ROM
    .bss  : { *(.bss*) *(COMMON) } > ROM
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}

ASSERT((NetMenuHook  & ~1) == CAVE_ORIGIN + 0x00, "NetMenuHook must be at cave+0x00")
ASSERT((NetLabelHook & ~1) == CAVE_ORIGIN + 0x20, "NetLabelHook must be at cave+0x20")
ASSERT(SIZEOF(.data) == 0, "no writable globals")
ASSERT(SIZEOF(.bss)  == 0, "no writable globals")
ASSERT(SIZEOF(.text) <= CAVE_SIZE, "code does not fit in the 4 KB cave")
