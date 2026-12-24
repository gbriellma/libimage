/* predict.c - Intra prediction, and motion between frames */

#include "lora/lora_internal.h"

LORAI_HOT void lorai_intra(const lora_codec_t *v, const uint8_t *q, int n, int left, int top, int mode,
                           int16_t *p)
{
    int dc = 128, w = v->w;
    if (mode == P_DC && (left || top)) {
        int s = 0, m = n * (left + top);
        for (int i = 0; i < n; i++) {
            if (left) s += q[i * w - 1];
            if (top) s += q[i - w];
        }
        dc = (s + m / 2) / m;
    }
    if (mode == P_GRADIENT && v->c.tool[LORA_PLANE]) { /* from each side to the far corner of the other one */
        int right = q[n - 1 - w], low = q[(n - 1) * w - 1];
        for (int r = 0; r < n; r++)
            for (int i = 0; i < n; i++)
                p[r * n + i] = (int16_t)(((n - 1 - i) * q[r * w - 1] + (i + 1) * right +
                                          (n - 1 - r) * q[i - w] + (r + 1) * low + n) /
                                         (2 * n));
        return;
    }
    for (int r = 0; r < n; r++)
        for (int i = 0; i < n; i++)
            p[r * n + i] = (int16_t)(mode == P_DC     ? dc
                                     : mode == P_LEFT ? q[r * w - 1]
                                     : mode == P_TOP  ? q[i - w]
                                                      : limit(q[r * w - 1] + q[i - w] - q[-w - 1], 255));
}

/* Block of n x n of a reference at a distance in quarters of a pixel; beyond the border, the border goes on.
 * The result has rows of MB. */
LORAI_HOT void lorai_motion(const lora_codec_t *v, const uint8_t *q, int n, int x, int y, int mx, int my,
                            int taps, uint8_t *p)
{
    static const LORAI_RAM int8_t
        f4[3][6] = {{0, -4, 54, 16, -2, 0}, {0, -4, 36, 36, -4, 0}, {0, -2, 16, 54, -4, 0}},
        soft[3][6] = {{0, -2, 51, 17, -2, 0}, {0, -2, 34, 34, -2, 0}, {0, -2, 17, 51, -2, 0}},
        f6[3][6] = {{2, -9, 57, 19, -7, 2}, {2, -10, 40, 40, -10, 2}, {2, -7, 19, 57, -9, 2}};
    int fx = mx & 3, fy = my & 3, w = v->w, big = n + 5;
    uint8_t edge[21 * 21];
    x += mx >> 2;
    y += my >> 2;
    if (x < 2 || y < 2 || x + n + 3 > v->w || y + n + 3 > v->h) {
        for (int r = 0; r < big; r++) {
            const uint8_t *s = q + limit(y - 2 + r, v->h - 1) * w;
            for (int i = 0; i < big; i++) edge[r * big + i] = s[limit(x - 2 + i, w - 1)];
        }
        q = edge + 2 * big + 2;
        w = big;
    } else
        q += y * w + x;
    if (!fx && !fy) {
        for (int r = 0; r < n; r++) memcpy(p + r * MB, q + r * w, (size_t)n);
        return;
    }
    if (taps == 2) {
        int a = (4 - fx) * (4 - fy), b = fx * (4 - fy), c = (4 - fx) * fy, d = fx * fy;
        for (int r = 0; r < n; r++, q += w, p += MB)
            for (int i = 0; i < n; i++)
                p[i] = (uint8_t)((a * q[i] + b * q[i + 1] + c * q[i + w] + d * q[i + w + 1] + 8) >> 4);
        return;
    }
    const int8_t(*f)[6] = taps == 4 ? f4 : taps == 5 ? soft : f6;
#define FILTER(q, s, t)                                                                                      \
    (taps < 6 ? t[1] * (q)[-(s)] + t[2] * (q)[0] + t[3] * (q)[s] + t[4] * (q)[2 * (s)]                       \
              : t[0] * (q)[-2 * (s)] + t[1] * (q)[-(s)] + t[2] * (q)[0] + t[3] * (q)[s] +                    \
                    t[4] * (q)[2 * (s)] + t[5] * (q)[3 * (s)])
    if (!fx || !fy) {
        const int8_t *t = f[(fx ? fx : fy) - 1];
        int s = fx ? 1 : w;
        for (int r = 0; r < n; r++, q += w, p += MB)
            for (int i = 0; i < n; i++) p[i] = (uint8_t)limit((FILTER(q + i, s, t) + 32) >> 6, 255);
        return;
    }
    int16_t a[21 * MB];
    const int8_t *t = f[fx - 1], *u = f[fy - 1];
    int skip = taps < 6; /* rows that a short filter does not use */
    for (int r = skip; r < big - skip; r++) {
        const uint8_t *z = q + (r - 2) * w;
        for (int i = 0; i < n; i++) a[r * MB + i] = (int16_t)FILTER(z + i, 1, t);
    }
    for (int r = 0; r < n; r++, p += MB)
        for (int i = 0; i < n; i++) {
            const int16_t *z = a + (r + 2) * MB + i;
            p[i] = (uint8_t)limit((FILTER(z, MB, u) + 2048) >> 12, 255);
        }
#undef FILTER
}

LORAI_HOT static int middle(int a, int b, int c)
{
    return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
}

LORAI_HOT static const int16_t *vector_at(const lora_codec_t *v, const block_t *self, int m, int x8, int y8)
{
    static const int16_t none[2];
    if (x8 < 0 || y8 < 0 || x8 >= 2 * v->mw) return none;
    int at = y8 / 2 * v->mw + x8 / 2;
    return (at == m ? self : &v->mb[at])->mv[(y8 & 1) * 2 + (x8 & 1)];
}

/* Vectors around the macroblock (part -1) or one of its quarters. */
LORAI_HOT void lorai_neighbours(const lora_codec_t *v, const block_t *self, int m, int part,
                                const int16_t **a, const int16_t **b, const int16_t **c)
{
    int x = m % v->mw * 2 + (part > 0 ? part & 1 : 0), y = m / v->mw * 2 + (part > 0 ? part >> 1 : 0),
        n = part < 0 ? 2 : 1;
    *a = vector_at(v, self, m, x - 1, y);
    *b = vector_at(v, self, m, x, y - 1);
    *c = part == 3 || x + n >= 2 * v->mw ? vector_at(v, self, m, x - 1, y - 1)
                                         : vector_at(v, self, m, x + n, y - 1);
}

LORAI_HOT void lorai_guess_motion(const lora_codec_t *v, const block_t *self, int m, int part, int *px,
                                  int *py)
{
    const int16_t *a, *b, *c;
    lorai_neighbours(v, self, m, part, &a, &b, &c);
    if (m < v->mw && part < 2) {
        *px = a[0];
        *py = a[1];
        return;
    }
    *px = middle(a[0], b[0], c[0]);
    *py = middle(a[1], b[1], c[1]);
}

LORAI_HOT int lorai_candidates(const lora_codec_t *v, int m,
                               int16_t to[4][2]) /* motions a copied macroblock may have */
{
    static const int16_t none[2];
    const int16_t *a[4];
    int px, py, n = 1, most = v->c.tool[LORA_MERGE];
    lorai_neighbours(v, NULL, m, -1, &a[0], &a[1], &a[2]);
    a[3] = none;
    lorai_guess_motion(v, NULL, m, -1, &px, &py);
    to[0][0] = (int16_t)px;
    to[0][1] = (int16_t)py;
    for (int i = 0; i < 4 && n < most; i++) {
        int old = 0;
        for (int j = 0; j < n; j++) old |= to[j][0] == a[i][0] && to[j][1] == a[i][1];
        if (!old) {
            to[n][0] = a[i][0];
            to[n][1] = a[i][1];
            n++;
        }
    }
    return n;
}
