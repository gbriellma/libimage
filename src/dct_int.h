#ifndef DCT_INT_H
#define DCT_INT_H

/* Shared 2-D driver for the inverse of the multiplier-free transforms.
 *
 * A kernel computes x = L * D^-1 * T^t * X, where D holds the squared row norms
 * and L is their least common multiple, so everything stays integer. The scale
 * L^2 is removed once, after both passes: rounding between them would charge
 * the approximations with an error that is not part of the published transform.
 *
 * Headroom: the row sums of |L * D^-1 * T^t| are at most 76 (j=7), and
 * limgi_dequantize() bounds the coefficients to DEQUANT_LIMIT = 2^18, so the largest
 * intermediate is 76^2 * 2^18 < 2^31. */

#include "../include/internal.h"

typedef void (*int_transform_1d)(const int32_t x[8], int32_t y[8]);

/* Always inlined: a constant divisor compiles to a multiplication, while a
 * run-time one costs 128 divisions per block. */
#define INT_2D_INLINE static inline __attribute__((always_inline))

INT_2D_INLINE void inverse_int_2d(const int32_t *in, int32_t *out,
                                  int_transform_1d kernel, int32_t scale)
{
    int32_t temp[64], x[8], y[8];

    for (int c = 0; c < 8; c++) {
        for (int r = 0; r < 8; r++) x[r] = in[r * 8 + c];
        kernel(x, y);
        for (int r = 0; r < 8; r++) temp[r * 8 + c] = y[r];
    }
    for (int r = 0; r < 8; r++) {
        kernel(temp + r * 8, y);
        for (int c = 0; c < 8; c++)
            out[r * 8 + c] = codec_div_round_symm(y[c], scale * scale);
    }
}

/* Decoder of frames v1 and v2, which rounded between the two passes. */
INT_2D_INLINE void inverse_int_legacy_2d(const int32_t *in, int32_t *out,
                                         int_transform_1d kernel, int32_t scale)
{
    int32_t temp[64], x[8], y[8];

    for (int c = 0; c < 8; c++) {
        for (int r = 0; r < 8; r++) x[r] = in[r * 8 + c];
        kernel(x, y);
        for (int r = 0; r < 8; r++) temp[r * 8 + c] = codec_div_round_symm(y[r], scale);
    }
    for (int r = 0; r < 8; r++) {
        kernel(temp + r * 8, y);
        for (int c = 0; c < 8; c++)
            out[r * 8 + c] = codec_div_round_symm(y[c], scale);
    }
}

#endif
