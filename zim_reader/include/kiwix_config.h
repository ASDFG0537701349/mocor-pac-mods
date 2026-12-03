#ifndef KIWIX_CONFIG_H
#define KIWIX_CONFIG_H

/*
 * Kiwix-style Offline ZIM Reader for UNIWA V2000 (UMS9117 / Mocor RTOS)
 * -------------------------------------------------------------------------
 * Strict C89/C90-compatible embedded configuration for 240x320 keypad phones.
 */

/* Target screen dimensions (UNIWA V2000 = 240x320 IPS) */
#ifndef KIWIX_SCREEN_W
#define KIWIX_SCREEN_W 240
#endif

#ifndef KIWIX_SCREEN_H
#define KIWIX_SCREEN_H 320
#endif

/*
 * Memory budget settings for UMS9117 Mocor RTOS (48 MB total system RAM;
 * total app footprint stays well under ~350 KB).
 */
#ifndef KIWIX_IO_CHUNK_SIZE
#define KIWIX_IO_CHUNK_SIZE 8192
#endif

#ifndef KIWIX_MAX_ARTICLE_BYTES
#define KIWIX_MAX_ARTICLE_BYTES 131072 /* 128 KB raw HTML cap per article */
#endif

#ifndef KIWIX_MAX_TEXT_BYTES
#define KIWIX_MAX_TEXT_BYTES 98304 /* 96 KB rendered UTF-8 output buffer */
#endif

#ifndef KIWIX_MAX_LINES
#define KIWIX_MAX_LINES 3072
#endif

#ifndef KIWIX_MAX_LINKS
#define KIWIX_MAX_LINKS 512
#endif

#ifndef KIWIX_MAX_ANCHORS
#define KIWIX_MAX_ANCHORS 128
#endif

#ifndef KIWIX_MAX_HEADINGS
#define KIWIX_MAX_HEADINGS 96
#endif

#ifndef KIWIX_FIND_MAX_HITS
#define KIWIX_FIND_MAX_HITS 128
#endif

#ifndef KIWIX_MAX_MIMES
#define KIWIX_MAX_MIMES 64
#endif

#ifndef KIWIX_MAX_MIME_LEN
#define KIWIX_MAX_MIME_LEN 64
#endif

#ifndef KIWIX_MAX_PATH
#define KIWIX_MAX_PATH 260
#endif

#ifndef KIWIX_MAX_TITLE
#define KIWIX_MAX_TITLE 192
#endif

#ifndef KIWIX_MAX_URL
#define KIWIX_MAX_URL 256
#endif

#ifndef KIWIX_MAX_SPLIT_PARTS
#define KIWIX_MAX_SPLIT_PARTS 32 /* Up to 32 x 4GB = 128 GB on FAT32 SD */
#endif

#ifndef KIWIX_SEARCH_MAX_RESULTS
#define KIWIX_SEARCH_MAX_RESULTS 32
#endif

#ifndef KIWIX_RECENT_SEARCHES
#define KIWIX_RECENT_SEARCHES 8
#endif

#ifndef KIWIX_HISTORY_MAX
#define KIWIX_HISTORY_MAX 32
#endif

#ifndef KIWIX_BOOKMARKS_MAX
#define KIWIX_BOOKMARKS_MAX 48
#endif

#ifndef KIWIX_MAX_ARCHIVE_FILES
#define KIWIX_MAX_ARCHIVE_FILES 24
#endif

/* Maximum decompression window allowed to avoid Mocor heap exhaustion */
#ifndef KIWIX_MAX_DECOMP_WINDOW
#define KIWIX_MAX_DECOMP_WINDOW (8u * 1024u * 1024u)
#endif

/* Bounded streaming scan window for deep title substring search */
#ifndef KIWIX_DEEP_SEARCH_SCAN_LIMIT
#define KIWIX_DEEP_SEARCH_SCAN_LIMIT 40000u
#endif

/* Default SD card ZIM directory & config paths */
#ifdef PLATFORM_MOCOR
#define KIWIX_DEFAULT_DIR   "E:\\ZIM"
#define KIWIX_FALLBACK_DIR  "E:\\"
#define KIWIX_BOOKMARK_FILE "E:\\ZIM\\kiwix_bmk.txt"
#define KIWIX_CONFIG_FILE   "E:\\ZIM\\kiwix_cfg.txt"
#else
#define KIWIX_DEFAULT_DIR   "./zim"
#define KIWIX_FALLBACK_DIR  "."
#define KIWIX_BOOKMARK_FILE "./kiwix_bmk.txt"
#define KIWIX_CONFIG_FILE   "./kiwix_cfg.txt"
#endif

#endif /* KIWIX_CONFIG_H */
