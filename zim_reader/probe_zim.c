/* Host-only smoke probe for an actual ZIM archive. */
#include "zim_reader.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    zim_file_t zim;
    zim_dirent_t entry;
    kx_u32 index;
    char article[4096];
    size_t length = 0;
    kx_bool truncated = KX_FALSE;
    zim_decomp_err_t error;
    if (argc != 2) return 2;
    if (!zim_open(&zim, argv[1])) {
        fputs("cannot open ZIM\n", stderr);
        return 1;
    }
    printf("entries=%u clusters=%u title=%s\n",
           (unsigned)zim.hdr.entry_count, (unsigned)zim.hdr.cluster_count,
           zim.meta_title);
    if (!zim_find_main_page(&zim, &index) ||
        !zim_resolve_redirect(&zim, index, &entry)) {
        fputs("main page unavailable\n", stderr);
        zim_close(&zim);
        return 1;
    }
    error = zim_read_article(&zim, &entry, article, sizeof(article),
                             &length, &truncated);
    printf("main=%s bytes=%zu truncated=%d error=%d\n",
           zim_dirent_display_title(&entry), length, (int)truncated, (int)error);
    zim_close(&zim);
    return error == ZIM_DECOMP_OK && length > 0 ? 0 : 1;
}
