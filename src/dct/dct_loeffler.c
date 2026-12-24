/* dct_loeffler.c -- Loeffler 1989 DCT (float, single-precision)
 *
 * C. Loeffler, A. Ligtenberg, G. S. Moschytz, "Practical fast 1-D DCT
 * algorithms with 11 multiplications", ICASSP 1989.
 *
 * Forward and inverse follow the published flow graph: 11 multiplications and
 * 29 additions per 1-D transform. The graph computes sqrt(8) times the
 * orthonormal DCT-II, so its transpose is the inverse with the same gain. A
 * 2-D transform removes the resulting factor of 8 once, exactly.
 *
 * The arithmetic is single-precision; results are rounded to int32_t with
 * roundf(). The public interface (int32_t in/out) is unchanged.
 */

#include <math.h>
#include "dct/dct_float.h"

static const float C1F = 0.9807852804f;   /* cos(  pi/16) */
static const float S1F = 0.1950903220f;   /* sin(  pi/16) */
static const float C3F = 0.8314696123f;   /* cos(3*pi/16) */
static const float S3F = 0.5555702330f;   /* sin(3*pi/16) */
static const float C6F = 0.3826834324f;   /* cos(6*pi/16) */
static const float S6F = 0.9238795325f;   /* sin(6*pi/16) */
static const float SQRT2F     = 1.4142135624f;
static const float LOEFFLER_SCALE_1D = 0.3535533906f;  /* 1/sqrt(8) */
static const float LOEFFLER_SCALE_2D = 0.125f;

/* Plane rotation with three multiplications and three additions:
 * u = c*x + s*y, v = c*y - s*x. */
static inline void rotate(float x, float y, float c, float s_minus_c,
                          float s_plus_c, float *u, float *v)
{
    float common = c * (x + y);
    *u = common + s_minus_c * y;
    *v = common - s_plus_c * x;
}

static void forward(const float *src, float *dst)
{
    float s07 = src[0] + src[7], d07 = src[0] - src[7];
    float s16 = src[1] + src[6], d16 = src[1] - src[6];
    float s25 = src[2] + src[5], d25 = src[2] - src[5];
    float s34 = src[3] + src[4], d34 = src[3] - src[4];
    float e0 = s07 + s34, e1 = s16 + s25;
    dst[0] = e0 + e1;
    dst[4] = e0 - e1;
    rotate(s16-s25, s07-s34, SQRT2F*C6F, SQRT2F*(S6F-C6F),
           SQRT2F*(S6F+C6F), &dst[2], &dst[6]);

    float a4, a5, a6, a7;
    rotate(d34, d07, C3F, S3F-C3F, S3F+C3F, &a4, &a7);
    rotate(d25, d16, C1F, S1F-C1F, S1F+C1F, &a5, &a6);
    float b4 = a4 + a6, b6 = a4 - a6;
    float b7 = a7 + a5, b5 = a7 - a5;
    dst[1] = b7 + b4;
    dst[7] = b7 - b4;
    dst[3] = b5 * SQRT2F;
    dst[5] = b6 * SQRT2F;
}

/* Transpose of forward(): every branch is walked backwards. */
static void inverse(const float *src, float *dst)
{
    float e0 = src[0] + src[4], e1 = src[0] - src[4];
    float e2, e3;
    rotate(src[6], src[2], SQRT2F*C6F, SQRT2F*(S6F-C6F), SQRT2F*(S6F+C6F), &e3, &e2);
    float s07 = e0 + e3, s34 = e0 - e3;
    float s16 = e1 + e2, s25 = e1 - e2;

    float b7 = src[1] + src[7], b4 = src[1] - src[7];
    float b5 = src[3] * SQRT2F, b6 = src[5] * SQRT2F;
    float a4 = b4 + b6, a6 = b4 - b6;
    float a7 = b7 + b5, a5 = b7 - b5;
    float d07, d16, d25, d34;
    rotate(a7, a4, C3F, S3F-C3F, S3F+C3F, &d07, &d34);
    rotate(a6, a5, C1F, S1F-C1F, S1F+C1F, &d16, &d25);

    dst[0] = s07 + d07;
    dst[7] = s07 - d07;
    dst[1] = s16 + d16;
    dst[6] = s16 - d16;
    dst[2] = s25 + d25;
    dst[5] = s25 - d25;
    dst[3] = s34 + d34;
    dst[4] = s34 - d34;
}

/* Inverse used by frames v1 and v2. Kept verbatim, orthonormal gain included,
 * because rounding ties depend on the order of the float operations. */
static void inverse_v2(const float *src, float *dst)
{
    float z0=src[0]*2.0f, z1=src[1]*2.0f, z2=src[2]*2.0f, z3=src[3]*2.0f;
    float z4=src[4]*2.0f, z5=src[5]*2.0f, z6=src[6]*2.0f, z7=src[7]*2.0f;

    float t0 = z0 * SQRT2F, t4 = z4 * SQRT2F;
    float e0_2 = t0 + t4, e1_2 = t0 - t4;
    float e2_2 = 2.0f * (C6F * z2 - S6F * z6);
    float e3_2 = 2.0f * (S6F * z2 + C6F * z6);

    float s07_4 = e0_2 + e3_2, s34_4 = e0_2 - e3_2;
    float s16_4 = e1_2 + e2_2, s25_4 = e1_2 - e2_2;

    float n0 = C3F*z1 + S1F*z3 + C1F*z5 - S3F*z7;
    float n1 = C1F*z1 - C3F*z3 - S3F*z5 + S1F*z7;
    float n2 = S1F*z1 + S3F*z3 - C3F*z5 - C1F*z7;
    float n3 = S3F*z1 + C1F*z3 - S1F*z5 + C3F*z7;

    float d07_4 = (n0 + n3) * SQRT2F;
    float d34_4 = (n0 - n3) * SQRT2F;
    float d16_4 = (n1 + n2) * SQRT2F;
    float d25_4 = (n1 - n2) * SQRT2F;

    dst[0]   = (s07_4 + d07_4) / 8.0f;
    dst[7] = (s07_4 - d07_4) / 8.0f;
    dst[1]   = (s16_4 + d16_4) / 8.0f;
    dst[6] = (s16_4 - d16_4) / 8.0f;
    dst[2] = (s25_4 + d25_4) / 8.0f;
    dst[5] = (s25_4 - d25_4) / 8.0f;
    dst[3] = (s34_4 + d34_4) / 8.0f;
    dst[4] = (s34_4 - d34_4) / 8.0f;
}

void limgi_dct_loeffler_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, forward, LOEFFLER_SCALE_1D);
}

void limgi_idct_loeffler_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, inverse, LOEFFLER_SCALE_1D);
}

void limgi_dct_loeffler_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, forward, LOEFFLER_SCALE_2D, 0);
}

void limgi_idct_loeffler_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, inverse, LOEFFLER_SCALE_2D, 1);
}

void limgi_idct_loeffler_legacy_2d(const int32_t *in, int32_t *out)
{
    inverse_float_legacy_2d(in, out, inverse_v2);
}
