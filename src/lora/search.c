/* search.c - Motion search */

#include "lora/lora_internal.h"

LORAI_HOT float lorai_contrast(const uint8_t *s, int w) /* squared distance to the mean */
{
    int a = 0, b = 0;
    for (int r = 0; r < MB; r++, s += w)
        for (int i = 0; i < MB; i++) {
            a += s[i];
            b += s[i] * s[i];
        }
    return (float)(b - (int)((int64_t)a * a >> 8));
}

LORAI_HOT float lorai_square_error(const uint8_t *a, int w, const uint8_t *p)
{
    int s = 0;
    for (int r = 0; r < MB; r++, a += w, p += MB)
        for (int i = 0; i < MB; i++) {
            int d = a[i] - p[i];
            s += d * d;
        }
    return (float)s;
}

/* Sum of the squared differences between a block and the reference at (fx, fy) quarters of a pixel, bilinear.
 * Differences stop at 127 and each product loses its fraction, as in the vector instructions of the ESP32-S3.
 */
#if LORAI_SIMD_S3
#define squares lorai_squares_s3
#else
LORAI_HOT static int squares(const uint8_t *s, int w, const uint8_t *q, int u, int n, int fx, int fy)
{
    int e = 0, a[17][16];
    if (!fx && !fy) {
        for (int r = 0; r < n; r++, s += w, q += u)
            for (int i = 0; i < n; i++) {
                int d = s[i] - q[i];
                d = d > 127 ? 127 : d < -128 ? -128 : d;
                e += d * d;
            }
        return e;
    }
    for (int r = 0; r < n + (fy > 0); r++, q += u)
        for (int i = 0; i < n; i++) {
            int x = q[i] - 128;
            if (fx) {
                x = ((x * (4 - fx)) >> 2) + (((q[i + 1] - 128) * fx) >> 2) + 1;
                x = x > 127 ? 127 : x;
            }
            a[r][i] = x;
        }
    for (int r = 0; r < n; r++, s += w)
        for (int i = 0; i < n; i++) {
            int x = a[r][i], d;
            if (fy) {
                x = ((x * (4 - fy)) >> 2) + ((a[r + 1][i] * fy) >> 2) + 1;
                x = x > 127 ? 127 : x;
            }
            d = s[i] - 128 - x;
            d = d > 127 ? 127 : d < -128 ? -128 : d;
            e += d * d;
        }
    return e;
}
#endif
/* Sum of absolute differences with a block of the reference, stopping early; positions between pixels are
 * bilinear. */
LORAI_HOT static int distance(const lora_codec_t *v, const uint8_t *s, const uint8_t *ref, int n, int x,
                              int y, int mx, int my, int stop)
{
    int fx = mx & 3, fy = my & 3, w = v->w, u = w, e = 0, bx = x + (mx >> 2), by = y + (my >> 2);
    uint8_t p[256];
    const uint8_t *q = ref + by * w + bx;
    if (v->c.tool[LORA_SQUARE]) {
        uint8_t edge[17 * 32 + 16], *a = (uint8_t *)(((uintptr_t)edge + 15) & ~(uintptr_t)15);
        if (bx < 0 || by < 0 || bx + n + 1 > w || by + n + 1 > v->h) {
            for (int r = 0; r <= n; r++) {
                const uint8_t *t = ref + limit(by + r, v->h - 1) * w;
                for (int i = 0; i <= n; i++) a[r * 32 + i] = t[limit(bx + i, w - 1)];
            }
            q = a;
            u = 32;
        }
        return squares(s, w, q, u, n, fx, fy);
    }
    if (fx || fy || bx < 0 || by < 0 || bx + n > w || by + n > v->h) {
        lorai_motion(v, ref, n, x, y, mx, my, 2, p);
        q = p;
        u = MB;
    }
    for (int r = 0; r < n && e < stop; r++, s += w, q += u)
        for (int i = 0; i < n; i += 4)
            e += abs(s[i] - q[i]) + abs(s[i + 1] - q[i + 1]) + abs(s[i + 2] - q[i + 2]) +
                 abs(s[i + 3] - q[i + 3]);
    return e;
}

/* From a table made for each row of macroblocks. */
LORAI_HOT static float quick_cost(const lora_codec_t *v, int dx, int dy)
{
    int u = unit_of(v) - 1;
    dx = abs(dx) >> u;
    dy = abs(dy) >> u;
    return (dx < 64 ? v->bits[0][dx] : lorai_difference_cost(v, 0, dx)) +
           (dy < 64 ? v->bits[1][dy] : lorai_difference_cost(v, 1, dy));
}

LORAI_HOT float lorai_search(const lora_codec_t *v, const block_t *self, const uint8_t *s, const uint8_t *ref,
                             int m, int part, int px, int py, int16_t *to)
{
    static const LORAI_RAM int8_t around8[8][2] = {{0, -1},  {-1, 0}, {1, 0},  {0, 1},
                                                   {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    int n = part < 0 ? MB : 8, x = m % v->mw * MB + (part > 0 ? (part & 1) * 8 : 0),
        y = m / v->mw * MB + (part > 0 ? (part >> 1) * 8 : 0), low = unit_of(v), range = 96, bx = 0, by = 0;
    const int16_t *a[3], none[2] = {0, 0};
    float best = 1e30f, root = (v->c.tool[LORA_SQUARE] ? v->lambda : v->root) * v->c.num[LORA_NUM_MOTION];
#define TRY(cx, cy)                                                                                          \
    do {                                                                                                     \
        int cx_ = (cx), cy_ = (cy);                                                                          \
        if (abs(cx_) <= range && abs(cy_) <= range) {                                                        \
            float r_ = root * quick_cost(v, cx_ - px, cy_ - py);                                             \
            if (r_ < best) {                                                                                 \
                r_ += (float)distance(v, s, ref, n, x, y, cx_, cy_,                                          \
                                      best < 1e9f ? (int)(best - r_) + 1 : 1 << 30);                         \
                if (r_ < best) {                                                                             \
                    best = r_;                                                                               \
                    bx = cx_;                                                                                \
                    by = cy_;                                                                                \
                }                                                                                            \
            }                                                                                                \
        }                                                                                                    \
    } while (0)
    lorai_neighbours(v, self, m, part, &a[0], &a[1], &a[2]);
    TRY(px, py);
    if (part >= 0) TRY(to[0], to[1]);
    TRY(none[0], none[1]);
    for (int i = 0; i < 3; i++)
        if (a[i][0] != bx || a[i][1] != by) TRY(a[i][0], a[i][1]);
    int size = part < 0 ? v->c.tool[LORA_RANGE] * 4 : 4;
    if (bx & 3 || by & 3) TRY((bx + 2) & ~3, (by + 2) & ~3);
    for (; size >= low; size /= 2)
        for (int turn = 0; turn < (size < 4 ? 1 : 8); turn++) {
            int cx = bx, cy = by;
            for (int i = 0; i < (size < 4 && v->saving < 2 ? v->c.tool[LORA_FINE] : 4); i++)
                TRY(cx + around8[i][0] * size, cy + around8[i][1] * size);
            if (cx == bx && cy == by) break;
        }
#undef TRY
    to[0] = (int16_t)bx;
    to[1] = (int16_t)by;
    return best;
}
