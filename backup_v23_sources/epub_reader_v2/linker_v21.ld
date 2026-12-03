/* v21: EPUB/PDF reader.  Main code stays at 0x88EC0100 (limit 0x88ED8000: Games
 * hook lives at 0x88ED8000).  The PDF engine (section .pdf.text + pdf.o rodata)
 * lives in its own cave 0x88EE0000..0x88EE4000 (verified zero in v20). */
MEMORY {
    CAVE (rx) : ORIGIN = 0x88EC0100, LENGTH = 0x88ED8000 - 0x88EC0100
    DOCC (rx) : ORIGIN = 0x88EDA000, LENGTH = 0x2000
    PDFC (rx) : ORIGIN = 0x88EE0000, LENGTH = 0x4000
}

SECTIONS {
    .doc : {
        *(.doc.text)
        *doc_formats.o(.rodata*)
        . = ALIGN(4);
    } > DOCC

    .pdf : {
        *(.pdf.text)
        *pdf.o(.rodata*)
        . = ALIGN(4);
    } > PDFC

    .text 0x88EC0100 : {
        *(.text.hooks)
        *(.text*)
        *(.rodata*)
    } > CAVE

    .data : ALIGN(4) { *(.data*) } > CAVE
    .bss (NOLOAD) : ALIGN(4) { *(.bss*) *(COMMON) } > CAVE

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
        *(.note*)
    }
}
ASSERT(SIZEOF(.data) == 0, "no writable globals")
ASSERT(SIZEOF(.bss) == 0, "no writable globals")
