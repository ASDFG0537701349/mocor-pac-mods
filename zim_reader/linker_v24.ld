/* Three verified-zero regions in the v23 UserImg. The PAC builder checks
 * these byte ranges again before writing any output. */
ENTRY(ZimMenuHook)
MEMORY {
    A (rx) : ORIGIN = 0x88D9FD20, LENGTH = 0x88DAE000 - 0x88D9FD20
    B (rx) : ORIGIN = 0x88EF9E64, LENGTH = 0x88F00400 - 0x88EF9E64
    C (rx) : ORIGIN = 0x88F24158, LENGTH = 0x88F29000 - 0x88F24158
}
SECTIONS {
    .cave_a : {
        KEEP(*entry.o(.text.entry))
        *zstddeclib.o(.text* .rodata*)
        *tools_ui.o(.text* .rodata*)
    } > A
    .cave_b : {
        *kiwix_app.o(.text* .rodata*)
        *html_text.o(.text* .rodata*)
        *split_file.o(.text* .rodata*)
        *zim_decompress.o(.text* .rodata*)
        *kiwix_fonts.o(.text* .rodata*)
        *utf8_hebrew.o(.text* .rodata*)
    } > B
    .cave_c : {
        *zim_reader.o(.text* .rodata*)
        *pal_v2000.o(.text* .rodata*)
        *tiny_libc.o(.text* .rodata*)
        *zim_window.o(.text* .rodata*)
        *(.text* .rodata*)
    } > C
    .data : { *(.data*) } > C
    .bss (NOLOAD) : { *(.bss*) *(COMMON) } > C
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.note*) }
}
ASSERT(SIZEOF(.data) == 0, "no writable globals")
ASSERT(SIZEOF(.bss) == 0, "no writable globals")
ASSERT(ZimLabelHook == 0x88D9FD40, "label hook must be at cave A + 0x20")
