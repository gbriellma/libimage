/**
 * @file frame.h
 * @brief Compressed data to and from bytes
 */

#ifndef LIMG_FRAME_H
#define LIMG_FRAME_H

#include "libimage/types.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif

#endif /* LIMG_FRAME_H */
