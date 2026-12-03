#ifndef EPUB_H
#define EPUB_H

#include <stdint.h>
#include "mocor_api.h"

#define EPUB_MAX_CHAPTERS    400
#define EPUB_MAX_CHAPTER_SZ  (160 * 1024)   /* uncompressed XHTML per chapter (larger is truncated) */
#define EPUB_MAX_COMP_SZ     (256 * 1024)  /* refuse absurd compressed entries */
#define EPUB_MAX_LINES       16000

/* error codes */
#define EPUB_OK              0
#define EPUB_ERR_OPEN       -1   /* cannot open file */
#define EPUB_ERR_NOT_ZIP    -2   /* not a ZIP / damaged archive */
#define EPUB_ERR_NO_CONTENT -3   /* no readable chapters */
#define EPUB_ERR_NO_MEM     -4
#define EPUB_ERR_CHAPTER    -5   /* chapter damaged / unsupported compression */

typedef struct {
    uint32_t href_hash;    /* FNV-1a of normalised ZIP path (for TOC matching) */
    uint32_t local_off;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint16_t method;
    uint16_t pad;
    char     title[60];
} epub_chapter_t;          /* 80 bytes */

typedef struct {
    uint32_t text_off;     /* byte offset into clean_utf8 */
    uint16_t byte_len;
    uint8_t  is_heading;
    uint8_t  pad;
} epub_line_t;

typedef struct {
    SFS_HANDLE      file_handle;
    uint32_t        file_size;
    char            book_title[96];
    epub_chapter_t *chapters;
    uint16_t        chapter_count;
    uint16_t        cur_chapter;
    uint32_t        total_uncomp;   /* sum of chapter sizes (progress) */
    uint8_t         truncated;      /* current chapter was cut at EPUB_MAX_CHAPTER_SZ */
    uint8_t         pad0;
    uint16_t        chapter_cap;    /* entries allocated in chapters[] (sized to the book) */

    char           *clean_utf8;
    uint32_t        clean_len;

    epub_line_t    *lines;
    uint32_t        line_count;
    uint32_t        max_lines;
} epub_book_t;

typedef void (*epub_stage_fn)(void *ctx, uint8_t stage);
int  epub_open(epub_book_t *book, const uint16_t *wpath, epub_stage_fn cb, void *ctx);
void epub_close(epub_book_t *book);
int  epub_load_chapter(epub_book_t *book, uint16_t chapter_idx);
/* returns 0, or EPUB_ERR_NO_MEM if the line table could not be allocated */
int  epub_paginate(epub_book_t *book, uint32_t font_px, uint32_t max_px, int strip_nikud);
/* same as epub_paginate but uses a caller-supplied 256-wchar heap buffer */
int  epub_paginate_buf(epub_book_t *book, uint32_t font_px, uint32_t max_px, int strip_nikud, uint16_t *wbuf);
uint32_t epub_line_for_offset(const epub_book_t *book, uint32_t byte_off);

#endif
