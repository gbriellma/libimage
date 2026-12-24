/**
 * @file internal.h
 * @brief Internal implementation details for JPEG codec
 *
 * Loeffler and Matrix DCTs use float arithmetic internally (single-precision).
 * Approximate DCTs (RDCT, Silveira) remain pure int32. SCALE_CONST is kept
 * for quantization and approx-DCT norm correction. The public API (int32_t
 * in/out) is the same for all methods.
 */

#ifndef INTERNAL_H
#define INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "libimage.h"
#include "core/config.h"

/* Large buffers prefer PSRAM on ESP32 and fall back to internal RAM, so that
 * boards without PSRAM still work with images that fit. */
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define CODEC_CALLOC(n, sz) heap_caps_calloc_prefer((n), (sz), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT)
#define CODEC_CALLOC_SMALL(n, sz) heap_caps_calloc((n), (sz), MALLOC_CAP_8BIT)
#define CODEC_MALLOC(bytes) heap_caps_malloc_prefer((bytes), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT)
#define CODEC_MALLOC_SMALL(bytes) heap_caps_malloc((bytes), MALLOC_CAP_8BIT)
#define CODEC_FREE(p) heap_caps_free((p))
#define CODEC_YIELD_EVERY(b, n) do { if ((((b) + 1) & ((n)-1)) == 0) taskYIELD(); } while(0)
static inline int64_t codec_time_us(void) { return esp_timer_get_time(); }
#else
#define CODEC_CALLOC(n, sz) calloc((n), (sz))
#define CODEC_CALLOC_SMALL(n, sz) calloc((n), (sz))
#define CODEC_MALLOC(bytes) malloc((bytes))
#define CODEC_MALLOC_SMALL(bytes) malloc((bytes))
#define CODEC_FREE(p) free((p))
#define CODEC_YIELD_EVERY(b, n) ((void)0)
static inline int64_t codec_time_us(void) { return 0; }
#endif

static inline void *codec_alloc_zero_bytes(size_t bytes)
{
    void *p = CODEC_MALLOC(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

static inline void *codec_alloc_zero_small_bytes(size_t bytes)
{
    void *p = CODEC_MALLOC_SMALL(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

/* ========== Fixed-point arithmetic constants (SCALE = 2^13) ========== */
#define SCALE_BITS   13
#define SCALE_CONST  8192   /* 2^13 -- used by quantization and approx-DCT norm */

/* Approx-DCT norm factors: row norms squared = {8,6,4,6,8,6,4,6}
 * IDCT scale factor per row = LCM(8,6,4) / norm^2
 *   row 0,4 -> 24/8 = 3    row 1,3,5,7 -> 24/6 = 4    row 2,6 -> 24/4 = 6 */
#define APPROX_IDCT_SCALE {3, 4, 6, 4, 3, 4, 6, 4}

/* ========== Quantization tables (JPEG standard Q=50) ========== */
extern const int32_t limgi_Q50_LUMA[64];
extern const int32_t limgi_Q50_CHROMA[64];
/* limgi_ZIGZAG_ORDER[raster_pos] = zigzag_pos  - raster→zigzag mapping (Python/reference) */
extern const int32_t limgi_ZIGZAG_ORDER[64];
/* limgi_ZIGZAG_SCAN[zigzag_pos]  = raster_pos  - zigzag→raster mapping (RLE pipeline) */
extern const int32_t limgi_ZIGZAG_SCAN[64];

/* ========== DCT Functions - Loeffler Algorithm ========== */
void limgi_dct_loeffler_1d(const int32_t *input, int32_t *output);
void limgi_idct_loeffler_1d(const int32_t *input, int32_t *output);
void limgi_dct_loeffler_2d(const int32_t *input, int32_t *output);
void limgi_idct_loeffler_2d(const int32_t *input, int32_t *output);

/* ========== DCT Functions - Matrix Multiplication ========== */
void limgi_dct_matrix_1d(const int32_t *input, int32_t *output);
void limgi_idct_matrix_1d(const int32_t *input, int32_t *output);
void limgi_idct_matrix_legacy_2d(const int32_t *in, int32_t *out);
void limgi_idct_loeffler_legacy_2d(const int32_t *in, int32_t *out);
void limgi_dct_matrix_2d(const int32_t *input, int32_t *output);
void limgi_idct_matrix_2d(const int32_t *input, int32_t *output);

/* ========== DCT Functions - RDCT (Cintra-Bayer 2011) ========== */
void limgi_dct_rdct_2d(const int32_t *input, int32_t *output);
void limgi_idct_rdct_2d(const int32_t *input, int32_t *output);
void limgi_idct_rdct_legacy_2d(const int32_t *input, int32_t *output);

/* ========== DCT Functions - Silveira et al. 2022 ========== */
void limgi_dct_silveira_j3_2d(const int32_t *input, int32_t *output);
void limgi_idct_silveira_j3_2d(const int32_t *input, int32_t *output);
void limgi_idct_silveira_j3_legacy_2d(const int32_t *input, int32_t *output);
void limgi_dct_silveira_j7_2d(const int32_t *input, int32_t *output);
void limgi_idct_silveira_j7_2d(const int32_t *input, int32_t *output);
void limgi_idct_silveira_j7_legacy_2d(const int32_t *input, int32_t *output);

/* ========== DCT Functions - Identity Transform ========== */
void limgi_dct_identity_2d(const int32_t *input, int32_t *output);
void limgi_idct_identity_2d(const int32_t *input, int32_t *output);

/* 2-D kernels of a method, or NULL if this build leaves it out. */
typedef void (*limgi_kernel_t)(const int32_t *in, int32_t *out);
limgi_kernel_t limgi_forward_dct(limg_dct_method_t method);
limgi_kernel_t limgi_inverse_dct(limg_dct_method_t method, int legacy);

/* ========== Quantization Functions ========== */
/* Largest dequantized magnitude. 8-bit samples produce at most 2^15 (j=7 DC),
 * plus half a quantization step at k = 32: below 2^17. */
#define DEQUANT_LIMIT (1 << 18)

/* Quantizes the first `count` coefficients in zig-zag order; the rest are 0. */
void limgi_quantize(const int32_t dct_block[64], const int32_t quant_table[64],
              int count, int32_t output[64]);
void limgi_dequantize(const int32_t quant_block[64], const int32_t quant_table[64],
                int32_t output[64]);
void limgi_legacy_quant_table(const int32_t base[64], float k, limg_dct_method_t method, int32_t output[64]);
void limgi_scale_quant_table(const int32_t base_table[64], float k,
                       int32_t output[64]);
void limgi_apply_approx_norm_correction(int32_t quant_table[64]);
void limgi_apply_class_norm_correction(int32_t *quant_table, int j);

/* Copies and checks the options that set the steps. */
limg_error_t limgi_read_quality(const limg_params_t *params, float *k);

/* Plain steps for luma [0] and chroma [1]. tables may be NULL. */
void limgi_base_steps(const limg_quant_tables_t *tables, int32_t base[2][64]);
void limgi_plain_steps(const limg_quant_tables_t *tables, float k, int32_t steps[2][64]);

/* Steps that also undo the row norms of an approximate transform. */
void limgi_kernel_steps(const limg_quant_tables_t *tables, float k, limg_dct_method_t method,
                        int32_t steps[2][64]);

/* Quantization by the exact step q * norm_i * norm_j, not rounded to an
 * integer, so that the levels match the plain q that a .jpg file declares. */
void limgi_quant_reciprocals(const int32_t quant_table[64], limg_dct_method_t method,
                       uint32_t reciprocals[64]);
void limgi_quantize_reciprocal(const int32_t dct_block[64], const uint32_t reciprocals[64],
                         int count, int32_t output[64]);

/* ========== Color Space Conversion (ITU-R BT.601) ========== */
void limgi_rgb_to_ycbcr(uint8_t r, uint8_t g, uint8_t b,
                  int32_t *y, int32_t *cb, int32_t *cr);
void limgi_ycbcr_to_rgb(int32_t y, int32_t cb, int32_t cr,
                  uint8_t *r, uint8_t *g, uint8_t *b);

/* ========== Utility Functions ========== */

static inline uint8_t clamp_uint8(int32_t value) {
    if (value < 0) return 0;
    if (value > 255) return 255;
    return (uint8_t)value;
}

/* Saturated blue or red rounds to +128, one above the 8-bit chroma range that
 * JFIF clamps to. Left alone, it overflows int16 in the j=7 DC coefficient. */
static inline int32_t clamp_chroma(int32_t value) {
    return value > 127 ? 127 : value;
}

/* Validate enum ranges */
static inline int limgi_valid_dct_method(int m) {
    return m >= LIMG_DCT_LOEFFLER && m <= LIMG_DCT_IDENTITY;
}
static inline int limgi_method_to_class_j(int m) {
    switch (m) {
        case LIMG_DCT_SILVEIRA_J3: return 3;
        case LIMG_DCT_SILVEIRA_J7: return 7;
        default: return -1;
    }
}
static inline int limgi_valid_colorspace(int c) {
    return c == LIMG_COLORSPACE_RGB || c == LIMG_COLORSPACE_GRAYSCALE;
}
static inline int limgi_valid_format(int f) {
    return f >= LIMG_FORMAT_RGB888 && f <= LIMG_FORMAT_UYVY;
}
static inline int limgi_valid_subsampling(int s) {
    return s >= LIMG_SUBSAMP_444 && s <= LIMG_SUBSAMP_420;
}
/* The encoder also takes 4:0:0; its output is ordinary grayscale. */
static inline int limgi_valid_subsampling_option(int s) {
    return limgi_valid_subsampling(s) || s == LIMG_SUBSAMP_400;
}
static inline int limgi_is_gray(limg_format_t format, limg_subsampling_t s) {
    return format == LIMG_FORMAT_GRAY8 || s == LIMG_SUBSAMP_400;
}
static inline int limgi_valid_coefficients(int n) {
    return n >= 0 && n <= 64;
}
static inline int limgi_valid_quality_factor(float q) {
    /* The upper bound keeps dequantized coefficients of valid streams below
     * DEQUANT_LIMIT. The experimental range is 0.1 to 0.8. */
    return isfinite(q) && q > 0.0f && q <= 32.0f;
}

/* Pixels averaged into one chroma sample, per direction. */
static inline int limgi_chroma_step_x(limg_subsampling_t s) { return s == LIMG_SUBSAMP_444 ? 1 : 2; }
static inline int limgi_chroma_step_y(limg_subsampling_t s) { return s == LIMG_SUBSAMP_420 ? 2 : 1; }

static inline int32_t codec_ceil_div_pos(int32_t v, int32_t d) {
    return v / d + ((v % d) != 0);
}

static inline int codec_checked_mul_i32(int32_t a, int32_t b, int32_t *out) {
    if (!out || a < 0 || b < 0) return 0;
    if (a != 0 && b > INT32_MAX / a) return 0;
    *out = a * b;
    return 1;
}

static inline int codec_checked_mul_size(size_t a, size_t b, size_t *out) {
    if (!out) return 0;
    if (a != 0u && b > SIZE_MAX / a) return 0;
    *out = a * b;
    return 1;
}

static inline int32_t codec_div_round_symm(int32_t num, int32_t den) {
    if (num >= 0) return (num + den / 2) / den;
    return (num - den / 2) / den;
}

static inline int codec_compute_block_geometry(int32_t width, int32_t height,
                                               limg_colorspace_t colorspace,
                                               limg_subsampling_t subsampling,
                                               int32_t *bx_out, int32_t *by_out,
                                               int32_t *num_luma_out, int32_t *num_chroma_out) {
    int32_t bx, by, num_luma, num_chroma;

    if (!limgi_valid_colorspace(colorspace) || !limgi_valid_subsampling(subsampling)) return 0;
    if (width <= 0 || height <= 0) return 0;

    bx = codec_ceil_div_pos(width, 8);
    by = codec_ceil_div_pos(height, 8);
    if (!codec_checked_mul_i32(bx, by, &num_luma)) return 0;

    if (colorspace == LIMG_COLORSPACE_GRAYSCALE) {
        num_chroma = 0;
        subsampling = LIMG_SUBSAMP_444;
    } else if (subsampling == LIMG_SUBSAMP_420) {
        int32_t mcx = codec_ceil_div_pos(width, 16);
        int32_t mcy = codec_ceil_div_pos(height, 16);
        if (!codec_checked_mul_i32(mcx, mcy, &num_chroma)) return 0;
    } else if (subsampling == LIMG_SUBSAMP_422) {
        int32_t mcx = codec_ceil_div_pos(width, 16);
        if (!codec_checked_mul_i32(mcx, by, &num_chroma)) return 0;
    } else {
        num_chroma = num_luma;
    }

    if (bx_out) *bx_out = bx;
    if (by_out) *by_out = by;
    if (num_luma_out) *num_luma_out = num_luma;
    if (num_chroma_out) *num_chroma_out = num_chroma;
    return 1;
}

/* ========== Zigzag + RLE ========== */
void limg_zigzag_scan(const int32_t block[64], int32_t output[64]);
void limg_zigzag_unscan(const int32_t zigzag[64], int32_t output[64]);

int32_t limg_rle_encode(const int32_t *quantized, int32_t num_blocks,
                        uint8_t *output, int32_t max_len);
int32_t limg_rle_decode(const uint8_t *input, int32_t input_len,
                        int32_t *quantized, int32_t num_blocks);
float limg_count_zeros_pct(const int32_t *quantized, int32_t num_blocks);

/* ========== Blocks from and to pixels ========== */

/* A whole image or a strip of it. */
typedef struct {
    const uint8_t *data;
    size_t stride;
    int32_t width, height;
    limg_format_t format;
} limgi_source_t;

void limgi_extract_luma(const limgi_source_t *src, int32_t bx, int32_t by, int32_t block[64]);

/* Each sample averages step_x by step_y pixels, both 1 or 2. */
void limgi_extract_chroma(const limgi_source_t *src, int32_t mcx, int32_t mcy,
                          int step_x, int step_y, int32_t cb_block[64], int32_t cr_block[64]);

void limgi_write_block_to_rgb(uint8_t *rgb, size_t stride, int32_t width, int32_t height,
                              int32_t bx, int32_t by,
                              const int32_t y_block[64],
                              const int32_t cb_block[64],
                              const int32_t cr_block[64]);

void limgi_write_block_to_gray(uint8_t *gray, size_t stride, int32_t width, int32_t height,
                               int32_t bx, int32_t by,
                               const int32_t y_block[64]);

void limgi_upsample_chroma_420(const int32_t chroma_8x8[64],
                         int32_t out_tl[64], int32_t out_tr[64],
                         int32_t out_bl[64], int32_t out_br[64]);

void limgi_upsample_chroma_422(const int32_t chroma_8x8[64],
                         int32_t out_left[64], int32_t out_right[64]);

#endif /* INTERNAL_H */
