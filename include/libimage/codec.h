/**
 * @file codec.h
 * @brief Images to quantized coefficients and back
 */

#ifndef LIMG_CODEC_H
#define LIMG_CODEC_H

#include "libimage/types.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif

#endif /* LIMG_CODEC_H */
