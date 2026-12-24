/**
 * @file types.h
 * @brief Errors, options, images and compressed data
 */

#ifndef LIMG_TYPES_H
#define LIMG_TYPES_H

#include <stddef.h>
#include <stdint.h>

/* Everything the shared library exports is marked with this. */
#if defined(_WIN32) && defined(LIMG_BUILD_DLL)
#define LIMG_API __declspec(dllexport)
#elif defined(__GNUC__) && !defined(_WIN32)
#define LIMG_API __attribute__((visibility("default")))
#else
#define LIMG_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LIMG_VERSION_MAJOR 3
#define LIMG_VERSION_MINOR 1
#define LIMG_VERSION_PATCH 0

/* ======================== Error codes ======================== */
typedef enum {
    LIMG_SUCCESS = 0,
    LIMG_ERROR_NULL_POINTER       = -1,
    LIMG_ERROR_INVALID_DIMENSIONS = -2,
    LIMG_ERROR_ALLOCATION_FAILED  = -3,
    LIMG_ERROR_INVALID_METHOD     = -4,
    LIMG_ERROR_INVALID_COLORSPACE = -5,
    LIMG_ERROR_INVALID_FRAME      = -6,
    LIMG_ERROR_BUFFER_TOO_SMALL   = -7,
    LIMG_ERROR_INVALID_SUBSAMPLING = -8,
    LIMG_ERROR_INVALID_QUALITY     = -9,
    LIMG_ERROR_WRITE_FAILED        = -10,  /* the output callback reported an error */
    LIMG_ERROR_INCOMPLETE_IMAGE    = -11,  /* stream closed before its last row */
    LIMG_ERROR_CHECKSUM            = -12,  /* frame v4 damaged in transit */
    LIMG_ERROR_UNSUPPORTED         = -13   /* options that cannot be combined, or left out of this build */
} limg_error_t;

/* ======================== DCT methods ======================== */
typedef enum {
    LIMG_DCT_LOEFFLER    = 0,  /* Loeffler 1989 float DCT, 11 multiplications */
    LIMG_DCT_MATRIX      = 1,  /* Orthonormal float matrix DCT reference */
    LIMG_DCT_RDCT        = 2,  /* RDCT -- Cintra & Bayer, IEEE SPL 2011 */
    LIMG_DCT_SILVEIRA_J3 = 3,  /* Silveira et al. 2022, Table I, j=3 */
    LIMG_DCT_SILVEIRA_J7 = 4,  /* Silveira et al. 2022, Table I, j=7 */
    LIMG_DCT_IDENTITY    = 5   /* No transform (validation only) */
} limg_dct_method_t;

/* ======================== Pixel formats ========================
 *
 * What the encoder reads. The decoder writes RGB888 or GRAY8. YUV samples use
 * the full 0 to 255 range, as JFIF does, and skip the color conversion. */
typedef enum {
    LIMG_FORMAT_RGB888    = 0,  /* R G B */
    LIMG_FORMAT_GRAY8     = 1,
    LIMG_FORMAT_RGB565    = 2,  /* 16 bits, low byte first: uint16_t on a little-endian CPU */
    LIMG_FORMAT_RGB565_BE = 3,  /* 16 bits, high byte first: what esp32-camera delivers */
    LIMG_FORMAT_YUYV      = 4,  /* 4:2:2 as Y0 Cb Y1 Cr */
    LIMG_FORMAT_UYVY      = 5   /* 4:2:2 as Cb Y0 Cr Y1 */
} limg_format_t;

/* ======================== Color spaces of compressed data ======================== */
typedef enum {
    LIMG_COLORSPACE_RGB       = 0,
    LIMG_COLORSPACE_GRAYSCALE = 1
} limg_colorspace_t;

/* ======================== Chroma subsampling ======================== */
typedef enum {
    LIMG_SUBSAMP_444 = 0,   /* No subsampling (default) */
    LIMG_SUBSAMP_422 = 1,   /* Horizontal 2:1 */
    LIMG_SUBSAMP_420 = 2,   /* Both dimensions 2:1 */
    LIMG_SUBSAMP_400 = 3    /* No color: the result is grayscale, and chroma is never computed */
} limg_subsampling_t;

/* ======================== Flags ======================== */
#define LIMG_FLAG_SKIP_QUANTIZATION  (1U << 0)
#define LIMG_FLAG_KEEP_COEFFS        (1U << 1)
#define LIMG_FLAG_LEGACY_DECODE      (1U << 2)

/* Parts of a .jpg to leave out; limg_compress() ignores them.
 *
 * Without APP0 (18 bytes) the file is still read by any common decoder.
 * Without the Huffman tables (432 bytes, or 216 in grayscale) only decoders
 * that assume the standard ones read it, as they do for Motion JPEG. Without
 * the quantization tables (138 or 69 bytes) the receiver must already have
 * them: see limg_jfif_write_tables(). */
#define LIMG_FLAG_JPG_OMIT_APP0           (1U << 4)
#define LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES (1U << 5)
#define LIMG_FLAG_JPG_OMIT_QUANT_TABLES   (1U << 6)

/* Encodes twice to use the best Huffman tables for the image. The file is
 * smaller and still standard, for twice the time and 4 KB more memory. Needs
 * the whole image: a stream returns LIMG_ERROR_UNSUPPORTED. */
#define LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN    (1U << 7)

/* ======================== Image structure ======================== */
/* Bytes that a row of pixels occupies, or 0 if the arguments are invalid. The
 * YUV formats store pixels in pairs, so an odd width takes one more. */
LIMG_API size_t limg_row_bytes(int32_t width, limg_format_t format);

typedef struct {
    int32_t width;
    int32_t height;
    limg_format_t format;
    uint8_t *data;
    size_t stride;  /* bytes from one row to the next; 0 = contiguous rows */
} limg_image_t;

/* ======================== Quality and quantization tables ========================
 *
 * The step of each coefficient is its table entry times a factor k: larger
 * steps give smaller files and more loss. k is set in one of two ways:
 *  - quality, from 1 to 100, on the scale that libjpeg made common;
 *  - quality_factor, which is k itself, up to 32. The published experiments
 *    use 0.1 to 0.8. */

/* Base steps in row order, from 1 to 255. */
typedef struct {
    uint8_t luma[64];
    uint8_t chroma[64];
} limg_quant_tables_t;

/* The k that corresponds to a quality from 1 to 100, or 0 outside that range.
 * 50 gives k = 1, 75 gives 0.5 and 90 gives 0.2. */
LIMG_API float limg_quality_to_factor(int quality);

/* Tables of ITU-T T.81 Annex K, the default. A starting point for custom ones. */
LIMG_API void limg_standard_tables(limg_quant_tables_t *tables);

/* ======================== Compression parameters ========================
 *
 * Only the quality is required. Start from zeroed parameters, as in
 * limg_params_t params = {.quality = 75}: zero means the default for every
 * other field, including those of future versions. */
typedef struct {
    float quality_factor;           /* k, used when quality is 0 */
    limg_dct_method_t dct_method;
    limg_subsampling_t subsampling; /* chroma subsampling mode */
    uint32_t flags;                 /* LIMG_FLAG_* bitmask */
    int quality;                    /* 1 to 100; overrides quality_factor */
    const limg_quant_tables_t *tables; /* NULL = standard; only read during the call */
    int coefficients;               /* keep only the first 1 to 64 of each block, in
                                     * zig-zag order; 0 = all */
} limg_params_t;

/* ======================== Compressed data ======================== */
typedef struct {
    int32_t width;
    int32_t height;
    float quality_factor;
    limg_dct_method_t dct_method;
    limg_colorspace_t colorspace;
    limg_subsampling_t subsampling;
    uint32_t flags;                 /* LIMG_FLAG_* (persisted from params) */

    int32_t num_blocks_y;           /* luma block count */
    int32_t num_blocks_chroma;      /* chroma block count (0 for grayscale) */

    int32_t *y_coeffs;              /* DCT coefficients (only if KEEP_COEFFS) */
    int32_t *y_quantized;
    int32_t *cb_coeffs;             /* NULL for grayscale */
    int32_t *cb_quantized;          /* NULL for grayscale */
    int32_t *cr_coeffs;             /* NULL for grayscale */
    int32_t *cr_quantized;          /* NULL for grayscale */

    uint32_t dct_kernel_us;         /* ESP-only profiling (see config.h): accumulated forward DCT time */
    uint32_t idct_kernel_us;        /* output written by limg_decompress (not const) */
    uint32_t dct_kernel_calls;      /* Number of 8x8 forward transform calls */
    uint32_t idct_kernel_calls;     /* output written by limg_decompress (not const) */

    int has_tables;                 /* nonzero if tables replaces the standard ones */
    limg_quant_tables_t tables;
} limg_compressed_t;

#ifdef __cplusplus
}
#endif

#endif /* LIMG_TYPES_H */
