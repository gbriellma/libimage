/**
 * @file jfif.h
 * @brief Standard .jpg output, whole or in strips
 */

#ifndef LIMG_JFIF_H
#define LIMG_JFIF_H

#include "libimage/types.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif

#endif /* LIMG_JFIF_H */
