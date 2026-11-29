/* dct_loeffler.c -- Loeffler 1989 DCT (float, single-precision)
 *
 * Exact trig constants replace the Q13 integer approximations.
 * All butterfly arithmetic runs in float; outputs are rounded to int32_t
 * via roundf(). The public interface (int32_t in/out) is unchanged.
 *
 * Forward normalization matches the orthonormal DCT-II:
 *   X[0] = sum(x) / (2*sqrt(2))          factor INV_2SQRT2
 *   X[2] = (C6*e2 + S6*e3) / 2           factor 0.5
 *   X[1..7 odd] = butterfly / (2*sqrt(2)) factor INV_2SQRT2
 *
 * Inverse: the structure mirrors the forward, divided by 8 at output.
 */

#include <math.h>
#include "dct_float.h"

static const float C1F = 0.9807852804f;   /* cos(  pi/16) */
static const float S1F = 0.1950903220f;   /* sin(  pi/16) */
static const float C3F = 0.8314696123f;   /* cos(3*pi/16) */
static const float S3F = 0.5555702330f;   /* sin(3*pi/16) */
static const float C6F = 0.3826834324f;   /* cos(6*pi/16) */
static const float S6F = 0.9238795325f;   /* sin(6*pi/16) */
static const float SQRT2F     = 1.4142135624f;
static const float LOEFFLER_SCALE_1D = 0.3535533906f;  /* 1/(2*sqrt(2)) */

/* -- Forward 1D DCT with stride ---------------------------------------- */
/* Three products for (c*x+s*y, c*y-s*x). */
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

    float a, b, c, minus_d;
    rotate(d07+d34, d07-d34, C3F, S3F-C3F, S3F+C3F, &a, &b);
    rotate(d16+d25, d16-d25, C1F, S1F-C1F, S1F+C1F, &c, &minus_d);
    dst[1] = a + c;
    dst[7] = b - minus_d;
    float ac = a - c, bd = b + minus_d;
    dst[3] = (ac + bd) * 0.7071067812f;
    dst[5] = (ac - bd) * 0.7071067812f;
}

/* -- Inverse 1D DCT with stride ---------------------------------------- */
static void inverse(const float *src, float *dst)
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


void dct_loeffler_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, forward, LOEFFLER_SCALE_1D);
}

void idct_loeffler_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, inverse, 1.0f);
}

void dct_loeffler_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, forward, 0.125f, 0, 0);
}

void idct_loeffler_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, inverse, 1.0f, 1, 0);
}

void idct_loeffler_legacy_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, inverse, 1.0f, 1, 1);
}
