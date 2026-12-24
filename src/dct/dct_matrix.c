/* dct_matrix.c -- Matrix DCT (orthonormal float reference)
 *
 * CF[k][n] = alpha_k * cos(pi*k*(2n+1)/16)
 *   alpha_0 = 1/sqrt(8),  alpha_k = 0.5 for k > 0
 *
 * Forward and inverse are simple float dot products with the same matrix
 * (it is orthonormal: inverse = transpose). Outputs are rounded to int32_t
 * via roundf(). The public interface (int32_t in/out) is unchanged.
 */

#include <math.h>
#include "dct/dct_float.h"

static const float CF[8][8] = {
    { 0.3535533906f,  0.3535533906f,  0.3535533906f,  0.3535533906f,  0.3535533906f,  0.3535533906f,  0.3535533906f,  0.3535533906f },
    { 0.4903926402f,  0.4157348062f,  0.2777851165f,  0.0975451610f, -0.0975451610f, -0.2777851165f, -0.4157348062f, -0.4903926402f },
    { 0.4619397663f,  0.1913417162f, -0.1913417162f, -0.4619397663f, -0.4619397663f, -0.1913417162f,  0.1913417162f,  0.4619397663f },
    { 0.4157348062f, -0.0975451610f, -0.4903926402f, -0.2777851165f,  0.2777851165f,  0.4903926402f,  0.0975451610f, -0.4157348062f },
    { 0.3535533906f, -0.3535533906f, -0.3535533906f,  0.3535533906f,  0.3535533906f, -0.3535533906f, -0.3535533906f,  0.3535533906f },
    { 0.2777851165f, -0.4903926402f,  0.0975451610f,  0.4157348062f, -0.4157348062f, -0.0975451610f,  0.4903926402f, -0.2777851165f },
    { 0.1913417162f, -0.4619397663f,  0.4619397663f, -0.1913417162f, -0.1913417162f,  0.4619397663f, -0.4619397663f,  0.1913417162f },
    { 0.0975451610f, -0.2777851165f,  0.4157348062f, -0.4903926402f,  0.4903926402f, -0.4157348062f,  0.2777851165f, -0.0975451610f },
};

/* -- Forward 1D DCT with stride ---------------------------------------- */
static void forward(const float *src, float *dst)
{
    for (int k = 0; k < 8; k++) {
        float sum = 0.0f;
        for (int n = 0; n < 8; n++)
            sum += (float)src[n] * CF[k][n];
        dst[k] = sum;
    }
}

/* -- Inverse 1D DCT with stride ---------------------------------------- */
static void inverse(const float *src, float *dst)
{
    for (int n = 0; n < 8; n++) {
        float sum = 0.0f;
        for (int k = 0; k < 8; k++)
            sum += (float)src[k] * CF[k][n];
        dst[n] = sum;
    }
}


void limgi_dct_matrix_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, forward, 1.0f);
}

void limgi_idct_matrix_1d(const int32_t *in, int32_t *out)
{
    transform_float_1d(in, out, inverse, 1.0f);
}

void limgi_dct_matrix_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, forward, 1.0f, 0);
}

void limgi_idct_matrix_2d(const int32_t *in, int32_t *out)
{
    transform_float_2d(in, out, inverse, 1.0f, 1);
}

void limgi_idct_matrix_legacy_2d(const int32_t *in, int32_t *out)
{
    inverse_float_legacy_2d(in, out, inverse);
}
