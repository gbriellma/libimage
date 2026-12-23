/* quantization.c - JPEG quantization tables and functions */

#include "../include/internal.h"

/* Standard JPEG luminance table (Q=50) */
const int32_t limgi_Q50_LUMA[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

const int32_t limgi_Q50_CHROMA[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

/* Zigzag scan order */
const int32_t limgi_ZIGZAG_ORDER[64] = {
     0,  1,  5,  6, 14, 15, 27, 28,
     2,  4,  7, 13, 16, 26, 29, 42,
     3,  8, 12, 17, 25, 30, 41, 43,
     9, 11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54,
    20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61,
    35, 36, 48, 49, 57, 58, 62, 63
};

void limgi_quantize(const int32_t dct_block[64], const int32_t quant_table[64],
              int count, int32_t output[64]) {
    if (count < 64) memset(output, 0, 64 * sizeof(output[0]));
    for (int n = 0; n < count; n++) {
        int i = count < 64 ? limgi_ZIGZAG_SCAN[n] : n;
        int32_t value = dct_block[i];
        uint32_t step = (uint32_t)quant_table[i];
        uint32_t magnitude = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
        uint32_t rounded = (magnitude + step / 2u) / step;
        output[i] = (int32_t)(value < 0 ? -(int64_t)rounded : rounded);
    }
}

/* Dequantization. A valid encoder never exceeds DEQUANT_LIMIT; corrupted or
 * hostile payloads can, and must not overflow the inverse transforms. */
void limgi_dequantize(const int32_t quant_block[64], const int32_t quant_table[64],
                int32_t output[64]) {
    for (int i = 0; i < 64; i++) {
        int64_t value = (int64_t)quant_block[i] * quant_table[i];
        if (value > DEQUANT_LIMIT) value = DEQUANT_LIMIT;
        if (value < -DEQUANT_LIMIT) value = -DEQUANT_LIMIT;
        output[i] = (int32_t)value;
    }
}

/* Scale quantization table with integer factor (no float) */
void limgi_scale_quant_table(const int32_t base_table[64], float k,
                       int32_t output[64]) {
    for (int i = 0; i < 64; i++) {
        int32_t scaled = (int32_t)(base_table[i] * k);
        output[i] = (scaled < 1) ? 1 : scaled;
    }
}

/* ========================================================================== *
 *  Approximate DCT norm correction (Cintra-Bayer 2011)
 *
 *  The transform matrix T has rows with squared norms:
 *    ||row_k||^2 = { 8, 6, 4, 6, 8, 6, 4, 6 }   for k = 0..7
 *
 *  The forward transform Y = T*x produces coefficients LARGER than the
 *  standard orthonormal DCT by a factor of ||row_k|| per dimension.
 *  For 2D, coefficient (i,j) is scaled by ||row_i|| * ||row_j||.
 *
 *  To ensure fair comparison with Loeffler/Matrix (which produce
 *  orthonormal-scale output), the quantization table is multiplied by
 *  these norm factors:
 *    Q_approx[i*8+j] = Q_std[i*8+j] * ||row_i|| * ||row_j||
 *
 *  This absorbs the normalization into the quantization step, keeping
 *  the forward transform truly multiplierless (additions only).
 * ========================================================================== */

/* Row norms * 1024:  sqrt(8)=2896, sqrt(6)=2508, sqrt(4)=2048 */
static const int32_t APPROX_NORM_1024[8] = {
    2896, 2508, 2048, 2508, 2896, 2508, 2048, 2508
};

void limgi_apply_approx_norm_correction(int32_t quant_table[64]) {
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 8; j++) {
            int32_t q = quant_table[i*8+j];
            int64_t product = (int64_t)q * APPROX_NORM_1024[i] * APPROX_NORM_1024[j];
            int32_t scaled = (int32_t)((product + (1 << 19)) >> 20);
            quant_table[i*8+j] = (scaled < 1) ? 1 : scaled;
        }
    }
}

/* Row norms * 1024 for the implemented Silveira et al. 2022 class
 * kernels. Index 0 is unused so the table can be addressed directly by
 * j = 1..7.
 *
 * The j=7 forward kernel computes 2*T(a) to avoid truncating the 1/2
 * coefficients. Its effective row norms are therefore doubled here, which
 * is equivalent to multiplying the 2-D quantization correction by 4. */
static const int32_t CLASS_NORM_1024[8][8] = {
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {2896, 2048, 2048, 2048, 2896, 2048, 2048, 2048},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {5792, 4344, 4096, 4344, 5792, 4344, 4096, 4344},
};

void limgi_apply_class_norm_correction(int32_t *quant_table, int j)
{
    if (!quant_table || (j != 3 && j != 7)) return;

    const int32_t *N = CLASS_NORM_1024[j];
    for (int i = 0; i < 8; i++) {
        for (int k = 0; k < 8; k++) {
            int32_t q = quant_table[i*8 + k];
            int64_t product = (int64_t)q * N[i] * N[k];
            int32_t scaled = (int32_t)((product + (1 << 19)) >> 20);
            quant_table[i*8 + k] = (scaled < 1) ? 1 : scaled;
        }
    }
}

/* ========== Quality and custom tables ========== */

/* libjpeg scales by 5000 / quality percent below 50 and by 200 - 2 * quality
 * above. Quality 1 would be k = 50; 32 is the largest supported. */
float limg_quality_to_factor(int quality)
{
    if (quality < 1 || quality > 100) return 0.0f;
    if (quality == 1) return 32.0f;
    if (quality < 50) return 50.0f / (float)quality;
    if (quality == 100) return 0.001f;      /* every step becomes 1 */
    return (float)(200 - 2 * quality) / 100.0f;
}

void limg_standard_tables(limg_quant_tables_t *tables)
{
    if (!tables) return;
    for (int i = 0; i < 64; i++) {
        tables->luma[i] = (uint8_t)limgi_Q50_LUMA[i];
        tables->chroma[i] = (uint8_t)limgi_Q50_CHROMA[i];
    }
}

limg_error_t limgi_read_quality(const limg_params_t *params, float *k)
{
    *k = params->quality ? limg_quality_to_factor(params->quality) : params->quality_factor;
    if (!limgi_valid_quality_factor(*k)) return LIMG_ERROR_INVALID_QUALITY;
    if (params->tables)
        for (int i = 0; i < 64; i++)
            if (params->tables->luma[i] == 0 || params->tables->chroma[i] == 0)
                return LIMG_ERROR_INVALID_QUALITY;
    return LIMG_SUCCESS;
}

void limgi_base_steps(const limg_quant_tables_t *tables, int32_t base[2][64])
{
    for (int i = 0; i < 64; i++) {
        base[0][i] = tables ? tables->luma[i] : limgi_Q50_LUMA[i];
        base[1][i] = tables ? tables->chroma[i] : limgi_Q50_CHROMA[i];
    }
}

void limgi_plain_steps(const limg_quant_tables_t *tables, float k, int32_t steps[2][64])
{
    int32_t base[2][64];
    limgi_base_steps(tables, base);
    for (int t = 0; t < 2; t++) limgi_scale_quant_table(base[t], k, steps[t]);
}

void limgi_kernel_steps(const limg_quant_tables_t *tables, float k, limg_dct_method_t method,
                        int32_t steps[2][64])
{
    limgi_plain_steps(tables, k, steps);
    for (int t = 0; t < 2; t++) {
        if (method == LIMG_DCT_RDCT) limgi_apply_approx_norm_correction(steps[t]);
        else limgi_apply_class_norm_correction(steps[t], limgi_method_to_class_j(method));
    }
}

#define RECIPROCAL_BITS 31

/* 2^31 / (q * norm_i * norm_j), rounded up. |coefficient| <= 2^15 keeps the
 * excess far below the distance to the next rounding threshold, so an integer
 * step gives exactly the result of limgi_quantize(). */
void limgi_quant_reciprocals(const int32_t quant_table[64], limg_dct_method_t method,
                       uint32_t reciprocals[64])
{
    static const int32_t ORTHONORMAL_1024[8] = {1024, 1024, 1024, 1024, 1024, 1024, 1024, 1024};
    const int32_t *norm = ORTHONORMAL_1024;
    if (method == LIMG_DCT_RDCT) norm = APPROX_NORM_1024;
    if (method == LIMG_DCT_SILVEIRA_J3) norm = CLASS_NORM_1024[3];
    if (method == LIMG_DCT_SILVEIRA_J7) norm = CLASS_NORM_1024[7];

    for (int i = 0; i < 64; i++) {
        uint64_t step = (uint64_t)quant_table[i] * (uint32_t)norm[i / 8] * (uint32_t)norm[i % 8];
        reciprocals[i] = (uint32_t)(((1ull << (RECIPROCAL_BITS + 20)) + step - 1) / step);
    }
}

void limgi_quantize_reciprocal(const int32_t dct_block[64], const uint32_t reciprocals[64],
                         int count, int32_t output[64])
{
    if (count < 64) memset(output, 0, 64 * sizeof(output[0]));
    for (int n = 0; n < count; n++) {
        int i = count < 64 ? limgi_ZIGZAG_SCAN[n] : n;
        int32_t value = dct_block[i];
        uint32_t magnitude = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
        int32_t level = (int32_t)(((uint64_t)magnitude * reciprocals[i] +
                                   (1ull << (RECIPROCAL_BITS - 1))) >> RECIPROCAL_BITS);
        output[i] = value < 0 ? -level : level;
    }
}

void limgi_legacy_quant_table(const int32_t base[64], float k, limg_dct_method_t method,
                        int32_t output[64])
{
    int32_t fixed = (int32_t)roundf(k * 1024.0f);
    const int32_t *norm = NULL;
    if (method == LIMG_DCT_RDCT) norm = APPROX_NORM_1024;
    if (method == LIMG_DCT_SILVEIRA_J3) norm = CLASS_NORM_1024[3];
    if (method == LIMG_DCT_SILVEIRA_J7) norm = CLASS_NORM_1024[7];
    for (int i = 0; i < 64; i++) {
        int32_t q = (base[i] * fixed) >> 10;
        if (q < 1) q = 1;
        if (norm) {
            q = (q * norm[i / 8] + 512) >> 10;
            q = (q * norm[i % 8] + 512) >> 10;
        }
        output[i] = q;
    }
}
