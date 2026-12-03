/* Page-image decoders for the File Reader (scanned PDF pages).
 * JPEG baseline (DCTDecode), CCITT G4 / G3-1D (CCITTFaxDecode), raw / Flate images (with PNG predictors).
 * Output: 8-bit grey, scaled (box filter) to the requested width while decoding, so a 2500x3500 scan
 * never needs a full-size buffer.  No globals, heap only, byte reads only. */
#ifndef IMG_DEC_H
#define IMG_DEC_H
#include <stdint.h>

enum { IMGF_RAW = 0, IMGF_DCT, IMGF_CCITT, IMGF_JBIG2, IMGF_JPX, IMGF_OTHER };

typedef struct {
    uint32_t w, h;          /* image size in samples */
    uint32_t cols, rows;    /* CCITT /Columns /Rows (0 = w / h) */
    uint8_t  bpc, ncomp;    /* bits per component; 1 grey, 3 RGB, 4 CMYK */
    uint8_t  filter;        /* IMGF_* after an optional Flate stage */
    uint8_t  pre_flate;     /* [/FlateDecode /DCTDecode]-style chain: inflate first */
    uint8_t  invert;        /* /Decode [1 0] */
    uint8_t  mask;          /* /ImageMask true */
    int8_t   k;             /* CCITT /K */
    uint8_t  black1;        /* CCITT /BlackIs1 */
    uint8_t  align;         /* CCITT /EncodedByteAlign */
    uint8_t  predictor;     /* Flate /Predictor */
    uint8_t  indexed;       /* /Indexed colour space (shown as grey levels of the index) */
    uint8_t  pad;
} img_info_t;

#define IMG_OK          0
#define IMG_ERR_FMT    -1   /* format not supported (progressive JPEG, JBIG2, JPEG 2000 ...) */
#define IMG_ERR_MEM    -2
#define IMG_ERR_DATA   -3   /* damaged data */
#define IMG_ERR_BIG    -4   /* larger than the memory limit */

/* Decodes data[0..len) into a heap grey buffer of ow x *oh (aspect kept). max_bytes limits every
 * intermediate buffer.  On success *out must be released with os_free(). */
int img_decode(const img_info_t *ii, const uint8_t *data, uint32_t len, uint32_t ow, uint32_t max_bytes,
               uint8_t **out, uint32_t *oh);

#endif
