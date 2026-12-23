/**
 * @file libimage.h
 * @brief Canonical JPEG-like codec API
 * @version 2.2.0
 *
 * Arithmetic regime:
 *  - public samples, coefficients, quantization, RLE and approximate DCTs use int32
 *  - Loeffler and Matrix DCTs use float internally and round back to int32
 *  - SCALE_CONST = 8192 (2^13) is kept for quantization/norm correction
 *  - flags-based params
 *  - block-based pipeline
 *  - grayscale fast path
 *  - 4:4:4 / 4:2:2 / 4:2:0 support
 *  - versioned frame header for experimental transport
 */

#ifndef LIMG_CODEC_H
#define LIMG_CODEC_H

#include <stddef.h>
#include <stdint.h>

/* Everything the shared library exports is marked with this. */
#if defined(__GNUC__) && !defined(_WIN32)
#define LIMG_API __attribute__((visibility("default")))
#else
#define LIMG_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LIMG_VERSION_MAJOR 2
#define LIMG_VERSION_MINOR 2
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

/* ======================== Zigzag + RLE ======================== */
LIMG_API int32_t limg_rle_encode(const int32_t *quantized, int32_t num_blocks,
                        uint8_t *output, int32_t max_len);
LIMG_API int32_t limg_rle_decode(const uint8_t *input, int32_t input_len,
                        int32_t *quantized, int32_t num_blocks);
LIMG_API void limg_zigzag_scan(const int32_t block[64], int32_t output[64]);
LIMG_API void limg_zigzag_unscan(const int32_t zigzag[64], int32_t output[64]);
LIMG_API float limg_count_zeros_pct(const int32_t *quantized, int32_t num_blocks);

/* ======================== Codec API ======================== */
LIMG_API limg_error_t limg_compress(const limg_image_t *image,
                           const limg_params_t *params,
                           limg_compressed_t **compressed);

/* NOTE: compressed is not const - idct_kernel_us/calls are written as profiling outputs. */
LIMG_API limg_error_t limg_decompress(limg_compressed_t *compressed,
                             limg_image_t **image);

/* Decodes into image->data, a buffer of `capacity` bytes that the caller owns.
 * image->stride is respected, with 0 for contiguous rows; the other fields are
 * overwritten. Nothing is written if the pixels do not fit: the result is then
 * LIMG_ERROR_BUFFER_TOO_SMALL. limg_decoded_size() tells how much is needed. */
LIMG_API limg_error_t limg_decompress_into(limg_compressed_t *compressed,
                                  limg_image_t *image, size_t capacity);

/* Bytes of the decoded pixels with contiguous rows, or 0 if invalid. */
LIMG_API size_t limg_decoded_size(const limg_compressed_t *compressed);

LIMG_API void limg_free_compressed(limg_compressed_t *compressed);
LIMG_API void limg_free_image(limg_image_t *image);

#ifndef ESP_PLATFORM
LIMG_API limg_error_t limg_compress_timed(const limg_image_t *image, const limg_params_t *params,
                                 limg_compressed_t **compressed, double *milliseconds);
LIMG_API limg_error_t limg_decompress_timed(limg_compressed_t *compressed, limg_image_t **image,
                                   double *milliseconds);
#endif

LIMG_API const char* limg_version(void);
LIMG_API const char* limg_error_string(limg_error_t error);

/* ======================== Standard .jpg output ========================
 *
 * Baseline JPEG (ITU-T T.81) in a JFIF container, readable by any decoder.
 * Every transform except LIMG_DCT_IDENTITY can be used. Quantization steps are
 * limited to 255, the largest that a baseline file can store, and dimensions
 * to 65535. LIMG_FLAG_SKIP_QUANTIZATION writes a file with all steps equal to 1.
 */

/* Receives the next bytes of the file. Returns 0, or nonzero to stop. */
typedef int (*limg_write_fn)(void *context, const uint8_t *data, size_t length);

/* Encodes a whole image. Nothing is allocated besides a context of about 4 KB. */
LIMG_API limg_error_t limg_jfif_encode(const limg_image_t *image, const limg_params_t *params,
                              limg_write_fn write, void *context);

/* Same, into memory. *length receives the file size. If it is greater than
 * capacity the result is LIMG_ERROR_BUFFER_TOO_SMALL and out is incomplete, so
 * out = NULL with capacity = 0 measures the file. */
LIMG_API limg_error_t limg_jfif_encode_buffer(const limg_image_t *image, const limg_params_t *params,
                                     uint8_t *out, size_t capacity, size_t *length);

/* Writes the tables alone, as an abbreviated stream of T.81 B.5: 574 bytes that
 * are sent once for many files made with the same quality and tables and with
 * both OMIT_..._TABLES flags. libjpeg reads such a stream before the files. For
 * other decoders, a complete file is this stream without its last 2 bytes
 * followed by the abbreviated file without its first 2. */
LIMG_API limg_error_t limg_jfif_write_tables(const limg_params_t *params,
                                    limg_write_fn write, void *context);

/* A size that no .jpg of this image exceeds, whatever its pixels, or 0 if the
 * arguments are invalid. Real files are far smaller: to reserve only what is
 * needed, measure the file or use a callback. */
LIMG_API size_t limg_jfif_max_size(int32_t width, int32_t height, limg_format_t format,
                              const limg_params_t *params);

/* Encodes an image that arrives in pieces, from top to bottom.
 *
 * write_rows accepts any number of rows; stride is the distance in bytes
 * between them, or 0 when they are contiguous. Rows that do not complete a
 * group of 8 (16 with 4:2:0) are copied to an internal buffer of that height.
 * After an error, every call returns it. close always releases the stream. */
typedef struct limg_stream limg_stream_t;

LIMG_API limg_error_t limg_stream_open(int32_t width, int32_t height, limg_format_t format,
                              const limg_params_t *params, limg_write_fn write, void *context,
                              limg_stream_t **stream);
LIMG_API limg_error_t limg_stream_write_rows(limg_stream_t *stream, const uint8_t *rows, size_t stride,
                                    int32_t count);
LIMG_API limg_error_t limg_stream_close(limg_stream_t *stream);

/* ======================== Minimal frame transport ========================
 *
 * For a receiver that already knows the parameters of the image. The
 * self-describing frame below is safer, for 24 bytes more.
 *
 * Transport frame v3:
 *   [0xA7][version=3][len_be32][payload...]
 *
 * The decoder also accepts the older formats and then sets
 * LIMG_FLAG_LEGACY_DECODE, which selects their quantization tables and rounding:
 *   v2: [0xA7][version=2][len_be32][payload...]
 *   v1: [0xA5][len_be16][payload...]
 *
 * The payload is the concatenation:
 *   [Y_RLE...][Cb_RLE...][Cr_RLE...]
 *
 * Decode context (method, quality factor, tables, colorspace, subsampling, flags)
 * must be supplied out-of-band by the caller.
 */

#define LIMG_FRAME_MAGIC_V1         0xA5u
#define LIMG_FRAME_MAGIC_V2         0xA7u
#define LIMG_FRAME_MAGIC            LIMG_FRAME_MAGIC_V2
#define LIMG_FRAME_VERSION          3u
#define LIMG_FRAME_V1_HEADER_SIZE   3
#define LIMG_FRAME_MINIMAL_HEADER_SIZE 6
#define LIMG_FRAME_V1_MAX_PAYLOAD_BYTES 0xFFFFu
#define LIMG_FRAME_MAX_PAYLOAD_BYTES    (INT32_MAX - LIMG_FRAME_MINIMAL_HEADER_SIZE)
#define LIMG_FRAME_MAX_TOTAL_BYTES      (LIMG_FRAME_MINIMAL_HEADER_SIZE + LIMG_FRAME_MAX_PAYLOAD_BYTES)

/* Backward-compatible aliases for older callers. */
#define LIMG_FRAME_MAX_PAYLOAD_LEN   LIMG_FRAME_MAX_PAYLOAD_BYTES
#define LIMG_FRAME_MAX_TOTAL_SIZE    LIMG_FRAME_MAX_TOTAL_BYTES

LIMG_API int32_t limg_frame_minimal_encode(const limg_compressed_t *comp,
                          uint8_t *out, int32_t max_len);

LIMG_API int32_t limg_frame_minimal_decode(const uint8_t *in, int32_t in_len,
                          limg_compressed_t *comp);

/* The payload alone, with no header at all: the smallest that can be sent.
 * frame_flags is 0 or LIMG_FRAME_HUFFMAN, the same on both sides. */
LIMG_API int32_t limg_frame_payload_encode(const limg_compressed_t *comp, uint32_t frame_flags,
                                  uint8_t *out, int32_t max_len);

LIMG_API int32_t limg_frame_payload_decode(const uint8_t *payload, int32_t payload_len, uint32_t frame_flags,
                                  limg_compressed_t *comp);

LIMG_API limg_compressed_t *limg_frame_alloc_compressed(int32_t width, int32_t height,
                                               limg_subsampling_t subsampling,
                                               limg_colorspace_t colorspace);

/* ======================== Self-describing frame (v4) ========================
 *
 * Carries everything the decoder needs, protected by CRC-32 (the one of zlib
 * and Ethernet). Integers are big-endian:
 *
 *   offset  size
 *        0     1  magic 0xA7
 *        1     1  version 4
 *        2     4  payload length
 *        6     4  width
 *       10     4  height
 *       14     4  quality factor, IEEE 754 single precision
 *       18     1  DCT method
 *       19     1  color space
 *       20     1  chroma subsampling
 *       21     1  flags: LIMG_FLAG_SKIP_QUANTIZATION, LIMG_FLAG_LEGACY_DECODE,
 *                 bit 3 for custom tables, and the LIMG_FRAME_* below
 *       22     4  CRC-32 of bytes 0 to 21
 *       26     n  payload: 128 bytes of custom tables, if any, then the levels
 *     26+n     4  CRC-32 of the payload
 *
 * The header has its own CRC so that a receiver can trust the length before
 * the rest arrives. limg_frame_minimal_decode() does not accept this version.
 */

/* Changes to the default frame. The receiver learns them from the header.
 *
 * HUFFMAN codes the levels as a .jpg does, instead of run lengths: around a
 * quarter of the size, for more processing. It fails with
 * LIMG_ERROR_UNSUPPORTED for levels beyond the range of baseline JPEG, which
 * only happen with steps close to 1 or without quantization.
 * NO_PAYLOAD_CRC saves 4 bytes and the time to compute them, for links that
 * already detect errors. The header keeps its own.
 * OMIT_TABLES leaves out custom tables that the receiver already has. */
#define LIMG_FRAME_OMIT_TABLES     (1U << 4)
#define LIMG_FRAME_NO_PAYLOAD_CRC  (1U << 5)
#define LIMG_FRAME_HUFFMAN         (1U << 6)

#define LIMG_FRAME_V4_HEADER_SIZE  26
#define LIMG_FRAME_V4_OVERHEAD     (LIMG_FRAME_V4_HEADER_SIZE + 4)

typedef struct {
    int32_t width;
    int32_t height;
    float quality_factor;
    limg_dct_method_t dct_method;
    limg_colorspace_t colorspace;
    limg_subsampling_t subsampling;
    uint32_t flags;
    size_t payload_size;
    size_t frame_size;              /* header, payload and checksums */
    uint32_t frame_flags;           /* LIMG_FRAME_* */
    int has_tables;                 /* made with custom tables */
} limg_frame_info_t;

/* A size that no frame of this data exceeds, with any flags, or 0 if the data
 * is invalid. */
LIMG_API size_t limg_frame_max_size(const limg_compressed_t *comp);

/* Writes a frame. frame_flags = 0 is the default. *length receives its size. */
LIMG_API limg_error_t limg_frame_encode(const limg_compressed_t *comp, uint32_t frame_flags,
                               uint8_t *out, size_t capacity, size_t *length);

/* Reads the header from its first LIMG_FRAME_V4_HEADER_SIZE bytes. */
LIMG_API limg_error_t limg_frame_info(const uint8_t *in, size_t length, limg_frame_info_t *info);

/* Checks a frame, then allocates and fills the structure that
 * limg_decompress() takes. Bytes after the frame are ignored. tables is only
 * used, and then required, for a frame made with LIMG_FRAME_OMIT_TABLES. */
LIMG_API limg_error_t limg_frame_decode(const uint8_t *in, size_t length,
                               const limg_quant_tables_t *tables, limg_compressed_t **comp);

/* ======================== COBS framing ========================
 *
 * Consistent Overhead Byte Stuffing: eliminates 0x00 from payload,
 * allowing 0x00 as unambiguous frame delimiter on UART.
 *
 * These helpers operate only on the COBS body.
 * Adding/removing 0x00 delimiters on the wire is the caller's responsibility.
 *
 * COBS overhead: max 1 byte per 254 input bytes (~0.4%).
 */
LIMG_API int32_t limg_cobs_encode(const uint8_t *input, int32_t input_len,
                         uint8_t *output, int32_t max_len);
LIMG_API int32_t limg_cobs_decode(const uint8_t *input, int32_t input_len,
                         uint8_t *output, int32_t max_len);

/* Max COBS overhead for a given input length */
#define LIMG_COBS_MAX_ENCODED_LEN(n) ((n) + ((n) / 254) + 1)

#ifdef __cplusplus
}
#endif

#endif /* LIMG_CODEC_H */
