/* dct_class.c -- Silveira et al. 2022 DCT-like transforms
 *
 * Implements the retained instances from Table I of:
 *   T. L. T. da Silveira, D. R. Canterle, D. F. G. Coelho,
 *   V. A. Coutinho, F. M. Bayer, R. J. Cintra,
 *   "A Class of Low-complexity DCT-like Transforms for Image and
 *    Video Coding", 2022.
 *
 * Retained instances:
 *   j=3: a = [1,0,0,1,1,0,0,1]
 *   j=7: a = [1,1/2,1/2,1,1,1/2,1/2,1]
 *
 * Forward kernels are specialized addition-only forms. For j=7 the
 * implementation computes 2*T(a) in the 1-D pass so that the 1/2
 * coefficients from the paper are represented exactly without lossy right
 * shifts. The rows are orthogonal but not unit-norm, so the inverse applies
 * D^-1 T^T with small integer row-scale factors expressed as additions. The
 * common denominator is removed once, after both 1-D passes (see dct_int.h).
 */

#include "dct/dct_int.h"

static inline int32_t x2_i32(int32_t x) { return x + x; }
static inline int32_t x4_i32(int32_t x)
{
    int32_t x2 = x2_i32(x);
    return x2 + x2;
}
static inline int32_t x8_i32(int32_t x)
{
    int32_t x4 = x4_i32(x);
    return x4 + x4;
}
static inline int32_t x9_i32(int32_t x) { return x8_i32(x) + x; }
static inline int32_t x16_i32(int32_t x)
{
    int32_t x8 = x8_i32(x);
    return x8 + x8;
}
static inline int32_t x18_i32(int32_t x) { return x16_i32(x) + x2_i32(x); }

static void transpose_8x8(int32_t *m)
{
    for (int y = 0; y < 8; y++) {
        int32_t *row = m + (y << 3);
        for (int x = y + 1; x < 8; x++) {
            int32_t *a = row + x;
            int32_t *b = m + (x << 3) + y;
            int32_t t = *a;
            *a = *b;
            *b = t;
        }
    }
}

static void dct_j3_1d_stride(const int32_t *src, int s, int32_t *dst)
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

    int32_t s07 = x0+x7, s16 = x1+x6, s25 = x2+x5, s34 = x3+x4;
    int32_t d07 = x0-x7, d16 = x1-x6, d25 = x2-x5, d34 = x3-x4;
    int32_t outer = s07+s34, inner = s16+s25;
    dst[0] = outer+inner;
    dst[1] = d07+d16;
    dst[2] = s07-s34;
    dst[3] = -d25-d34;
    dst[4] = outer-inner;
    dst[5] = d07-d16;
    dst[6] = s25-s16;
    dst[7] = d25-d34;
}

static void inverse_j3(const int32_t *src, int32_t *dst)
{
    int32_t z0 = src[0];
    int32_t z1 = x2_i32(src[1]);
    int32_t z2 = x2_i32(src[2]);
    int32_t z3 = x2_i32(src[3]);
    int32_t z4 = src[4];
    int32_t z5 = x2_i32(src[5]);
    int32_t z6 = x2_i32(src[6]);
    int32_t z7 = x2_i32(src[7]);

    int32_t p = z0+z4, m = z0-z4;
    int32_t s07 = p+z2, s34 = p-z2, s16 = m-z6, s25 = m+z6;
    int32_t d07 = z1+z5, d16 = z1-z5;
    int32_t d25 = z7-z3, d34 = -z3-z7;
    dst[0] = s07+d07;
    dst[1] = s16+d16;
    dst[2] = s25+d25;
    dst[3] = s34+d34;
    dst[4] = s34-d34;
    dst[5] = s25-d25;
    dst[6] = s16-d16;
    dst[7] = s07-d07;
}

static void dct_j7_1d_stride(const int32_t *src, int s, int32_t *dst)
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

    /* Implements 2*T(a) for the j=7 instance from Table 1. Scaling by
     * two removes the rational 1/2 coefficients without truncation.
     * 22 additions as in eq. (5); the doublings take the place of shifts. */
    int32_t s07 = x0+x7, s16 = x1+x6, s25 = x2+x5, s34 = x3+x4;
    int32_t d07 = x0-x7, d16 = x1-x6, d25 = x2-x5, d34 = x3-x4;
    int32_t outer = s07+s34, inner = s16+s25;
    dst[0] = x2_i32(outer+inner);
    dst[1] = x2_i32(d07+d16)+d25;
    dst[2] = x2_i32(s07-s34);
    dst[3] = d07-x2_i32(d25+d34);
    dst[4] = x2_i32(outer-inner);
    dst[5] = x2_i32(d07-d16)+d34;
    dst[6] = x2_i32(s25-s16);
    dst[7] = x2_i32(d25-d34)-d16;
}

static void inverse_j7(const int32_t *src, int32_t *dst)
{
    /* Odd rows: z = 16 X with coefficient 1, h = 8 X with coefficient 1/2. */
    int32_t h1 = x8_i32(src[1]), z1 = h1+h1;
    int32_t h3 = x8_i32(src[3]), z3 = h3+h3;
    int32_t h5 = x8_i32(src[5]), z5 = h5+h5;
    int32_t h7 = x8_i32(src[7]), z7 = h7+h7;
    int32_t z0 = x9_i32(src[0]), z4 = x9_i32(src[4]);
    int32_t z2 = x18_i32(src[2]), z6 = x18_i32(src[6]);

    int32_t p = z0+z4, m = z0-z4;
    int32_t s07 = p+z2, s34 = p-z2, s16 = m-z6, s25 = m+z6;
    int32_t d07 = z1+h3+z5, d16 = z1-z5-h7;
    int32_t d25 = h1-z3+z7, d34 = h5-z3-z7;
    dst[0] = s07+d07;
    dst[1] = s16+d16;
    dst[2] = s25+d25;
    dst[3] = s34+d34;
    dst[4] = s34-d34;
    dst[5] = s25-d25;
    dst[6] = s16-d16;
    dst[7] = s07-d07;
}

#define DEFINE_SILVEIRA(N, SCALE)                                              \
    void limgi_dct_silveira_j##N##_2d(const int32_t *in, int32_t *out)               \
    {                                                                          \
        int32_t tmp[64];                                                       \
        const int32_t *row_in = in;                                            \
        int32_t *row_tmp = tmp;                                                \
        for (int y = 0; y < 8; y++, row_in += 8, row_tmp += 8)                 \
            dct_j##N##_1d_stride(row_in, 1, row_tmp);                          \
        int32_t *out_row = out;                                                \
        for (int x = 0; x < 8; x++, out_row += 8)                              \
            dct_j##N##_1d_stride(tmp + x, 8, out_row);                         \
        transpose_8x8(out);                                                    \
    }                                                                          \
                                                                               \
    void limgi_idct_silveira_j##N##_2d(const int32_t *in, int32_t *out)              \
    {                                                                          \
        inverse_int_2d(in, out, inverse_j##N, SCALE);                          \
    }                                                                          \
                                                                               \
    void limgi_idct_silveira_j##N##_legacy_2d(const int32_t *in, int32_t *out)       \
    {                                                                          \
        inverse_int_legacy_2d(in, out, inverse_j##N, SCALE);                   \
    }

DEFINE_SILVEIRA(3, 8)
DEFINE_SILVEIRA(7, 144)
