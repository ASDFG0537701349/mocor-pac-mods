#ifndef EPUB_H
#define EPUB_H

#include <stdint.h>
#include "mocor_api.h"

#define EPUB_MAX_CHAPTERS   192
#define EPUB_MAX_LINES      4096
#define EPUB_MAX_CHAPTER_SZ (256 * 1024)

typedef struct {
    char     href[128];
    char     title[64];
    uint32_t local_off;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint16_t method;
} epub_chapter_t;

typedef struct {
    uint32_t text_off;     /* byte offset into clean_utf8 */
    uint16_t byte_len;     /* bytes in clean_utf8 for this wrapped line */
    uint8_t  is_heading;   /* 1 = heading line (h1..h6), 0 = body */
    uint8_t  pad;
} epub_line_t;

typedef struct {
    SFS_HANDLE     file_handle;
    uint16_t       wpath[260];
    char           book_title[96];
    epub_chapter_t *chapters;
    uint16_t       chapter_count;
    uint16_t       cur_chapter;

    char          *clean_utf8;
    uint32_t       clean_len;

    epub_line_t   *lines;
    uint32_t       line_count;
    uint32_t       max_lines;
} epub_book_t;

/* Open an EPUB file (UTF-16LE path), parse ZIP + OPF + TOC. Returns 0 on success, negative error code on failure. */
int  epub_open(epub_book_t *book, const uint16_t *wpath);
void epub_close(epub_book_t *book);

/* Load and strip HTML of chapter_idx into book->clean_utf8. Returns 0 on success. */
int  epub_load_chapter(epub_book_t *book, uint16_t chapter_idx);

/* Wrap book->clean_utf8 into book->lines for given font_size, max_px, and strip_nikud flag. */
void epub_paginate(epub_book_t *book, uint32_t font_size, uint32_t max_px, int strip_nikud);

/* Search for UTF-8 substring inside current chapter from start_line. Returns line index or -1. */
int  epub_find_in_chapter(const epub_book_t *book, const char *utf8_query, uint32_t start_line);

#endif
