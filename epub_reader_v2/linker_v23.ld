/* v23: File reader, sharing the mod area with games v22.
 *   CAVE 0x88EC0100..0x88ED4400  reader code + embedded typefaces (fonts_blob.h)
 *   DOCC 0x88ED4400..0x88ED6200  DOC/DOCX/TXT/RTF/HTML engine   (moved from 0x88EDA000: games G0)
 *   ---- 0x88ED6200..0x88ED8000  games G1;  0x88ED8000..0x88EDC000 games G0 (hooks)
 *   PDFC 0x88EE0000..0x88EE2500  scanned-page decoders (img_dec.c) (0x88EE2500.. games G2)
 *   the PDF engine (section .pdf.text + pdf.o rodata) now lives in CAVE */
MEMORY {
    CAVE (rx) : ORIGIN = 0x88EC0100, LENGTH = 0x88ED4400 - 0x88EC0100
    DOCC (rx) : ORIGIN = 0x88ED4400, LENGTH = 0x1E00
    PDFC (rx) : ORIGIN = 0x88EE0000, LENGTH = 0x2500
}

SECTIONS {
    .doc : {
        *(.doc.text)
        *doc_formats.o(.rodata*)
        . = ALIGN(4);
    } > DOCC

    .pdf : {
        *img_dec.o(.text* .rodata*)
        . = ALIGN(4);
    } > PDFC

    .text 0x88EC0100 : {
        *(.text.hooks)
        *(.text*)
        *(.pdf.text)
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
