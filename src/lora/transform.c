/* transform.c - Transforms of 4, 8 and 16 points in single precision */

#include "lora/lora_internal.h"

/* Orthonormal rows of the 4-point integer transform of H.264, or of the 8-point DCT. */
static void basis(int n, double *rows)
{
    static const int8_t h264[4][4] = {{1, 1, 1, 1}, {2, 1, -1, -2}, {1, -1, -1, 1}, {1, -2, 2, -1}};
    for (int f = 0; f < n; f++)
        for (int i = 0; i < n; i++)
            rows[f * n + i] = n == 4 ? h264[f][i] / sqrt(f & 1 ? 10.0 : 4.0)
                                     : sqrt((f ? 2.0 : 1.0) / n) *
                                           cos(3.14159265358979323846 * (2 * i + 1) * f / (2.0 * n));
}

LORAI_HOT static void rows_forward(const kernel_t *k, const float *x,
                                   float *y) /* leaves the transpose; rows are even or odd */
{
    int n = k->n;
    const float *t = k->fwd;
    for (int r = 0; r < n; r++, x += n, y++) {
        float e[8], o[8], a[4], b[4];
        if (n == 4) {
            float p = x[0] + x[3], q = x[1] + x[2], u = x[0] - x[3], w = x[1] - x[2];
            y[0] = t[0] * (p + q);
            y[4] = t[4] * u + t[5] * w;
            y[8] = t[8] * (p - q);
            y[12] = t[12] * u + t[13] * w;
            continue;
        }
        const float *z = x;
        int s = 1; /* rows of the 8-point part are s apart in the matrix */
        if (n == 16) {
            for (int i = 0; i < 8; i++) {
                e[i] = x[i] + x[15 - i];
                o[i] = x[i] - x[15 - i];
            }
            for (int f = 1; f < 16; f += 2) {
                const float *c = t + f * 16;
                y[f * 16] = c[0] * o[0] + c[1] * o[1] + c[2] * o[2] + c[3] * o[3] + c[4] * o[4] +
                            c[5] * o[5] + c[6] * o[6] + c[7] * o[7];
            }
            z = e;
            s = 2;
        }
        for (int i = 0; i < 4; i++) {
            a[i] = z[i] + z[7 - i];
            b[i] = z[i] - z[7 - i];
        }
        float p = a[0] + a[3], q = a[1] + a[2], u = a[0] - a[3], w = a[1] - a[2];
        const float *c = t + 2 * s * n, *d = t + 6 * s * n;
        y[0] = t[0] * (p + q);
        y[4 * s * n] = t[4 * s * n] * (p - q);
        y[2 * s * n] = c[0] * u + c[1] * w;
        y[6 * s * n] = d[0] * u + d[1] * w;
        for (int f = 1; f < 8; f += 2) {
            c = t + f * s * n;
            y[f * s * n] = c[0] * b[0] + c[1] * b[1] + c[2] * b[2] + c[3] * b[3];
        }
    }
}

LORAI_HOT static void rows_inverse(const kernel_t *k, const float *y, float *x)
{
    int n = k->n, h = n / 2;
    for (int r = 0; r < n; r++, y += n) {
        int last = n - 1;
        while (last >= 0 && y[last] == 0) last--;
        if (last < 0) {
            for (int i = 0; i < n; i++) x[i * n + r] = 0;
            continue;
        }
        for (int i = 0; i < h; i++) {
            float e = 0, o = 0;
            for (int f = 0; f <= last; f += 2) e += k->inv[f * n + i] * y[f];
            for (int f = 1; f <= last; f += 2) o += k->inv[f * n + i] * y[f];
            x[i * n + r] = e + o;
            x[(n - 1 - i) * n + r] = e - o;
        }
    }
}

LORAI_HOT void lorai_forward(const kernel_t *k, const float *x, float *y)
{
    float a[256];
    rows_forward(k, x, a);
    rows_forward(k, a, y);
}

LORAI_HOT void lorai_inverse(const kernel_t *k, const float *y, float *x)
{
    float a[256];
    rows_inverse(k, y, a);
    rows_inverse(k, a, x);
}

void lorai_set_kernel(kernel_t *k, int n)
{
    static const uint8_t far16[12] = {10, 13, 17, 23, 30, 40, 53, 70, 92, 121, 160, 211};
    double m[64];
    k->n = n;
    if (n < 16) basis(n, m);
    for (int f = 0; f < n; f++)
        for (int i = 0; i < n; i++) {
            if (n < 16) {
                k->fwd[f * n + i] = (float)m[f * n + i];
                k->inv[f * n + i] = (float)m[f * n + i];
            } else
                k->fwd[f * n + i] = k->inv[f * n + i] = (float)(sqrt((f ? 2.0 : 1.0) / n) *
                                                                cos(3.14159265358979323846 * (2 * i + 1) * f /
                                                                    (2.0 * n)));
        }
    for (int e = 0, at = 0; e < 2 * n - 1; e++)
        for (int i = 0; i <= e; i++) {
            int r = e & 1 ? i : e - i, q = e - r;
            if (r < n && q < n) k->scan[at++] = (uint8_t)(r * n + q);
        }
    for (int i = 0; i < n * n; i++) {
        int p = i;
        if (n == 8 && i >= 16) p = 16 + (i - 16) / 8;
        if (n == 16 && i >= 10)
            for (p = 10; p < 21 && i >= far16[p - 9]; p++);
        k->place[i] = (uint8_t)p;
        k->left[i] = k->top[i] = 256;
        for (int j = 0; j < i; j++) {
            if (k->scan[i] % n && k->scan[j] == k->scan[i] - 1) k->left[i] = (uint16_t)j;
            if (k->scan[j] == k->scan[i] - n) k->top[i] = (uint16_t)j;
        }
    }
}
