/* dct_approx.c -- RDCT / Cintra-Bayer 2011 approximate DCT (pure int32)
 *
 * The forward transform uses additions only -- independent of SCALE.
 * The inverse transform uses small integer norm factors expressed as
 * additions, preserving the multiplier-free arithmetic profile of the
 * approximation kernels.
 */

#include <stdint.h>
#include "dct/dct_int.h"

static inline int32_t x2_i32(int32_t x) { return x + x; }
static inline int32_t x3_i32(int32_t x) { return x + x + x; }
static inline int32_t x4_i32(int32_t x)
{
    int32_t x2 = x2_i32(x);
    return x2 + x2;
}
static inline int32_t x6_i32(int32_t x) { return x3_i32(x2_i32(x)); }

/* -- Forward 1D (additions only) --------------------------------------- */
static void dct_1d_stride(const int32_t *src, int s, int32_t *dst)
{
    const int32_t *p = src;
    int32_t x0 = *p; p += s;
    int32_t x1 = *p; p += s;
    int32_t x2 = *p; p += s;
    int32_t x3 = *p; p += s;
    int32_t x4 = *p; p += s;
    int32_t x5 = *p; p += s;
    int32_t x6 = *p; p += s;
    int32_t x7 = *p;

    /* Fast algorithm of Fig. 1: 22 additions. */
    int32_t s07 = x0+x7, s16 = x1+x6, s25 = x2+x5, s34 = x3+x4;
    int32_t d07 = x0-x7, d16 = x1-x6, d25 = x2-x5, d34 = x3-x4;
    int32_t outer = s07+s34, inner = s16+s25;
    dst[0] = outer+inner;
    dst[1] = d07+d16+d25;
    dst[2] = s07-s34;
    dst[3] = d07-d25-d34;
    dst[4] = outer-inner;
    dst[5] = d07-d16+d34;
    dst[6] = s25-s16;
    dst[7] = d25-d16-d34;
}

/* -- Inverse 1D, scaled by 24 ------------------------------------------- */
static void inverse(const int32_t *src, int32_t *dst)
{
    int32_t a0 = x3_i32(src[0]);
    int32_t a1 = x4_i32(src[1]);
    int32_t a2 = x6_i32(src[2]);
    int32_t a3 = x4_i32(src[3]);
    int32_t a4 = x3_i32(src[4]);
    int32_t a5 = x4_i32(src[5]);
    int32_t a6 = x6_i32(src[6]);
    int32_t a7 = x4_i32(src[7]);

    /* Transposed flow graph of the forward kernel. */
    int32_t p = a0+a4, m = a0-a4;
    int32_t s07 = p+a2, s34 = p-a2, s16 = m-a6, s25 = m+a6;
    int32_t d07 = a1+a3+a5, d16 = a1-a5-a7;
    int32_t d25 = a1-a3+a7, d34 = a5-a3-a7;
    dst[0] = s07+d07;
    dst[1] = s16+d16;
    dst[2] = s25+d25;
    dst[3] = s34+d34;
    dst[4] = s34-d34;
    dst[5] = s25-d25;
    dst[6] = s16-d16;
    dst[7] = s07-d07;
}

/* limgi_apply_approx_norm_correction() is defined in quantization.c */

/* -- Public API --------------------------------------------------------- */

void limgi_dct_rdct_2d(const int32_t *in, int32_t *out)
{
    int32_t temp[64];

    const int32_t *row_in = in;
    int32_t *row_tmp = temp;
    for (int y = 0; y < 8; y++, row_in += 8, row_tmp += 8)
        dct_1d_stride(row_in, 1, row_tmp);

    int32_t *out_row = out;
    for (int x = 0; x < 8; x++, out_row += 8)
        dct_1d_stride(temp + x, 8, out_row);

    for (int y = 0; y < 8; y++) {
        int32_t *row = out + (y << 3);
        for (int x = y+1; x < 8; x++) {
            int32_t *a = row + x;
            int32_t *b = out + (x << 3) + y;
            int32_t t = *a;
            *a = *b;
            *b = t;
        }
    }
}

void limgi_idct_rdct_2d(const int32_t *in, int32_t *out)
{
    inverse_int_2d(in, out, inverse, 24);
}

void limgi_idct_rdct_legacy_2d(const int32_t *in, int32_t *out)
{
    inverse_int_legacy_2d(in, out, inverse, 24);
}
