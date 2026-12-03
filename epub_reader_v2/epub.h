#ifndef EPUB_H
#define EPUB_H

#include <stdint.h>
#include "mocor_api.h"

#define EPUB_MAX_CHAPTERS    400
#define EPUB_MAX_CHAPTER_SZ  (160 * 1024)   /* uncompressed XHTML per chapter (larger is truncated) */
#define EPUB_MAX_COMP_SZ     (256 * 1024)  /* refuse absurd compressed entries */
#define EPUB_MAX_LINES       16000

/* document formats */
enum {
    DOC_FMT_NONE = 0,
    DOC_FMT_EPUB = 1,
    DOC_FMT_PDF  = 2,
    DOC_FMT_DOCX = 3,
    DOC_FMT_DOC  = 4,
    DOC_FMT_TXT  = 5,
    DOC_FMT_RTF  = 6,
    DOC_FMT_HTML = 7
};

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
    uint8_t  flags;        /* LINE_SYSFONT: measured (and so drawn) with the firmware font */
} epub_line_t;
#define LINE_SYSFONT 1

typedef struct {
    SFS_HANDLE      file_handle;
    uint32_t        file_size;
    char            book_title[96];
    epub_chapter_t *chapters;
    uint16_t        chapter_count;
    uint16_t        cur_chapter;
    uint32_t        total_uncomp;   /* sum of chapter sizes (progress) */
    uint8_t         truncated;      /* current chapter was cut at EPUB_MAX_CHAPTER_SZ */
    uint8_t         fmt;            /* DOC_FMT_* */
    uint16_t        chapter_cap;    /* entries allocated in chapters[] (sized to the book) */

    char           *clean_utf8;
    uint32_t        clean_len;

    epub_line_t    *lines;
    uint32_t        line_count;
    uint32_t        max_lines;

    void           *pdf;            /* pdf_t when the book is a PDF (pdf.c), else NULL */
    void           *doc_ctx;        /* doc_ctx_t for TXT/RTF/DOCX/DOC/HTML (doc_formats.c) */
    uint8_t         doc_trunc;      /* the whole document was too large and was cut at open */
    uint8_t         pad2[3];
} epub_book_t;

typedef void (*epub_stage_fn)(void *ctx, uint8_t stage);
int  epub_open(epub_book_t *book, const uint16_t *wpath, epub_stage_fn cb, void *ctx);
void epub_close(epub_book_t *book);
int  epub_load_chapter(epub_book_t *book, uint16_t chapter_idx);
/* returns 0, or EPUB_ERR_NO_MEM if the line table could not be allocated */
/* line-fit callback: how many of ws[0..n) fit in max_px (word wrap); 0 = use the firmware font */
typedef uint16_t (*epub_fit_fn)(void *ctx, const uint16_t *ws, uint16_t n, uint32_t max_px);
/* wbuf: caller-supplied 256-wchar heap buffer (keeps the stack small) */
int  epub_paginate_buf(epub_book_t *book, uint32_t font_px, uint32_t max_px, int strip_nikud, uint16_t *wbuf,
                       epub_fit_fn fit, void *fit_ctx);
uint32_t epub_line_for_offset(const epub_book_t *book, uint32_t byte_off);

/* pdf.c: PDF pages exposed as chapters of an epub_book_t */
int  pdf_open(epub_book_t *book, SFS_HANDLE h, uint32_t fsize, epub_stage_fn cb, void *ctx);
int  pdf_load_page(epub_book_t *book, uint16_t idx);
void pdf_close(epub_book_t *book);

/* doc_formats.c: TXT, RTF, DOCX, DOC, HTML/FB2 exposed as chapters */
int  doc_open(epub_book_t *book, uint8_t fmt, SFS_HANDLE h, uint32_t fsize, epub_stage_fn cb, void *ctx);
int  doc_load_chapter(epub_book_t *book, uint16_t idx);
void doc_close(epub_book_t *book);

/* shared ZIP / HTML helpers from epub.c */
int      epub_find_eocd(SFS_HANDLE h, uint32_t fsize, uint32_t *cd_off, uint32_t *cd_sz);
int      epub_zip_find(const uint8_t *cd, uint32_t cd_size, const char *target,
                       uint32_t *local_off, uint32_t *comp_sz, uint32_t *uncomp_sz, uint16_t *method);
uint8_t *epub_zip_extract(SFS_HANDLE h, uint32_t fsize, uint32_t local_off, uint32_t comp_sz,
                          uint32_t uncomp_sz, uint16_t method, uint32_t max_out, uint32_t *out_len, uint8_t *trunc);
uint32_t epub_html_to_utf8(const uint8_t *raw, uint32_t raw_len, char *dst, uint32_t cap);
int      epub_alloc_chapters(epub_book_t *book, uint32_t want);
int      epub_decode_entity(const char **src, const char *end, char *out);
int      epub_xml_get_attr(const char *tag, const char *tag_end, const char *attr, char *out, size_t cap);

/* search forward from (start_ch, start_off); returns 1 if found and sets out_ch/out_off */
/* scanned PDF page: main picture decoded to grey, ow wide (pdf.c). 0 ok, 1 no picture, <0 IMG_ERR_* */
int  pdf_page_image(epub_book_t *book, uint16_t idx, uint32_t ow, uint32_t max_bytes, uint8_t **out, uint32_t *oh);
int  epub_search(epub_book_t *book, const char *needle_utf8, uint16_t start_ch, uint32_t start_off,
                 uint16_t *out_ch, uint32_t *out_off);

#endif
