/* loop_filter.c - Filters applied to a frame before it becomes a reference */

#include "lora/lora_internal.h"

LORAI_HOT static void
deblock(lora_codec_t *v) /* smooths jumps that quantization explains, only where something was coded */
{
    int w = v->w;
    for (int dir = 0; dir < 2; dir++)
        for (int m = 0; m < v->mw * v->mh; m++) {
            const block_t *b = &v->mb[m];
            int x = m % v->mw * MB, y = m / v->mw * MB, across = dir ? w : 1, along = dir ? 1 : w,
                n = v->k[b->size].n, on = busy(b);
            if (b->split && n > 8) n = 8;
            if (!on) n = b->split ? 8 : MB;
            for (int e = 0; e < MB; e += n) {
                if (!e) {
                    if (!(dir ? y : x)) continue;
                    const block_t *o = &v->mb[dir ? m - v->mw : m - 1];
                    if (!on && !busy(o) && !o->split && !b->split && o->gold == b->gold &&
                        o->mv[0][0] == b->mv[0][0] && o->mv[0][1] == b->mv[0][1] && o->far[0] == b->far[0] &&
                        o->far[1] == b->far[1])
                        continue;
                }
                int a = (int)(v->step * (float)v->c.tool[LORA_DEBLOCK] / (float)(4 * (n > 8 ? 8 : n))),
                    half = a / 2;
                for (int i = 0; i < MB; i++) {
                    uint8_t *q = v->cur + y * w + x + e * across + i * along;
                    int p0 = q[-across], p1 = q[-2 * across], q0 = q[0], q1 = q[across], d = q0 - p0;
                    if (abs(d) >= a || abs(p1 - p0) >= half || abs(q1 - q0) >= half) continue;
                    d = (4 * d + p1 - q1 + 4) >> 3;
                    d = d > half ? half : d < -half ? -half : d;
                    q[-across] = (uint8_t)limit(p0 + d, 255);
                    q[0] = (uint8_t)limit(q0 - d, 255);
                    q[-2 * across] = (uint8_t)limit(p1 + (p0 + d - p1) / 4, 255);
                    q[across] = (uint8_t)limit(q1 + (q0 - d - q1) / 4, 255);
                }
            }
        }
}

/* Mean of shifted 8x8 Hadamard transforms without their small coefficients, on the macroblocks where
 * something was coded. */
LORAI_HOT static void hadamard(int *x)
{
    for (int dir = 0; dir < 2; dir++) {
        int s = dir ? 8 : 1, t = dir ? 1 : 8;
        for (int r = 0; r < 8; r++) {
            int *q = x + r * t, a[8];
            for (int i = 0; i < 4; i++) {
                a[i] = q[i * s] + q[(i + 4) * s];
                a[i + 4] = q[i * s] - q[(i + 4) * s];
            }
            for (int i = 0; i < 8; i += 4) {
                int b0 = a[i] + a[i + 2], b1 = a[i + 1] + a[i + 3], b2 = a[i] - a[i + 2],
                    b3 = a[i + 1] - a[i + 3];
                q[i * s] = b0 + b1;
                q[(i + 1) * s] = b0 - b1;
                q[(i + 2) * s] = b2 + b3;
                q[(i + 3) * s] = b2 - b3;
            }
        }
    }
}

LORAI_HOT static void spin(lora_codec_t *v)
{
    static const uint8_t grids[8][2] = {{4, 4}, {0, 0}, {4, 0}, {0, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}};
    int w = v->w, h = v->h, count = v->c.tool[LORA_SPIN], cut = (int)(8 * v->c.num[LORA_NUM_SPIN] * v->step);
    memset(v->sum, 0, sizeof(uint16_t) * (size_t)w * (size_t)h);
    for (int g = 0; g < count; g++)
        for (int by = -grids[g][1]; by < h; by += 8)
            for (int bx = -grids[g][0]; bx < w; bx += 8) {
                int x[64], need = 0, rest = 0;
                for (int c = 0; c < 4; c++) {
                    int cx = limit(bx + (c & 1) * 7, w - 1) / MB, cy = limit(by + (c >> 1) * 7, h - 1) / MB;
                    need |= busy(&v->mb[cy * v->mw + cx]);
                }
                if (!need) continue;
                for (int r = 0; r < 8; r++) {
                    const uint8_t *q = v->cur + limit(by + r, h - 1) * w;
                    for (int i = 0; i < 8; i++) x[r * 8 + i] = q[limit(bx + i, w - 1)];
                }
                hadamard(x);
                for (int i = 1; i < 64; i++) {
                    if (abs(x[i]) < cut)
                        x[i] = 0;
                    else
                        rest = 1;
                }
                if (rest)
                    hadamard(x);
                else
                    for (int i = 1; i < 64; i++) x[i] = x[0];
                for (int r = 0; r < 8; r++)
                    if (by + r >= 0 && by + r < h)
                        for (int i = 0; i < 8; i++)
                            if (bx + i >= 0 && bx + i < w)
                                v->sum[(by + r) * w + bx + i] = (uint16_t)(v->sum[(by + r) * w + bx + i] +
                                                                           limit((x[r * 8 + i] + 32) >> 6,
                                                                                 255));
            }
    for (int m = 0; m < v->mw * v->mh; m++)
        if (busy(&v->mb[m]))
            for (int r = 0; r < MB; r++) {
                int at = (m / v->mw * MB + r) * w + m % v->mw * MB;
                for (int i = 0; i < MB; i++) v->cur[at + i] = (uint8_t)((v->sum[at + i] + count / 2) / count);
            }
}

/* Linear filter with symmetric taps: the encoder solves for the ones that bring the picture closest to the
 * original. */
LORAI_HOT static void wiener_terms(const lora_codec_t *v, const uint8_t *q, int x, int y, int *f)
{
    int w = v->w, h = v->h, c = q[y * w + x], l = limit(x - 1, w - 1), r = limit(x + 1, w - 1),
        l2 = limit(x - 2, w - 1), r2 = limit(x + 2, w - 1);
    const uint8_t *m = q + y * w, *u = q + limit(y - 1, h - 1) * w, *d = q + limit(y + 1, h - 1) * w,
                  *u2 = q + limit(y - 2, h - 1) * w, *d2 = q + limit(y + 2, h - 1) * w;
    f[0] = m[l] + m[r] - 2 * c;
    f[1] = u[x] + d[x] - 2 * c;
    f[2] = u[l] + u[r] + d[l] + d[r] - 4 * c;
    f[3] = m[l2] + m[r2] - 2 * c;
    f[4] = u2[x] + d2[x] - 2 * c;
}

LORAI_HOT static void wiener_apply(lora_codec_t *v)
{
    memcpy(v->tmp, v->cur, (size_t)(v->w * v->h));
    for (int y = 0; y < v->h; y++)
        for (int x = 0; x < v->w; x++) {
            if (!busy(&v->mb[y / MB * v->mw + x / MB])) continue;
            int f[WTAPS], s = 64;
            wiener_terms(v, v->tmp, x, y, f);
            for (int i = 0; i < WTAPS; i++) s += v->taps[i] * f[i];
            v->cur[y * v->w + x] = (uint8_t)limit(v->cur[y * v->w + x] + (s >> 7), 255);
        }
}

static void wiener_find(const lora_codec_t *v, const uint8_t *px, int8_t *taps)
{
    double a[WTAPS][WTAPS + 1] = {{0}};
    int used = 0;
    for (int y = 0; y < v->h; y++)
        for (int x = y & 1; x < v->w; x += 2) { /* every other pixel is enough */
            if (!busy(&v->mb[y / MB * v->mw + x / MB])) continue;
            int f[WTAPS], e = px[y * v->w + x] - v->cur[y * v->w + x];
            wiener_terms(v, v->cur, x, y, f);
            used++;
            for (int i = 0; i < WTAPS; i++) {
                for (int j = i; j < WTAPS; j++) a[i][j] += f[i] * f[j];
                a[i][WTAPS] += f[i] * e;
            }
        }
    memset(taps, 0, WTAPS);
    if (used < 128) return;
    for (int i = 0; i < WTAPS; i++) {
        for (int j = 0; j < i; j++) a[i][j] = a[j][i];
    }
    for (int i = 0; i < WTAPS; i++) a[i][i] = a[i][i] * 1.001 + used;
    for (int i = 0; i < WTAPS; i++)
        for (int j = i + 1; j < WTAPS; j++) {
            double r = a[j][i] / a[i][i];
            for (int k = i; k <= WTAPS; k++) a[j][k] -= r * a[i][k];
        }
    for (int i = WTAPS - 1; i >= 0; i--) {
        for (int k = i + 1; k < WTAPS; k++) a[i][WTAPS] -= a[i][k] * a[k][WTAPS];
        a[i][WTAPS] /= a[i][i];
    }
    for (int i = 0; i < WTAPS; i++) {
        double t = a[i][WTAPS] * 128;
        taps[i] = (int8_t)(t > 40 ? 40 : t < -40 ? -40 : lround(t));
    }
}

LORAI_HOT void lorai_filters(lora_codec_t *v, const uint8_t *px) /* px: the original, in the encoder */
{
    if (v->c.tool[LORA_DEBLOCK]) deblock(v);
    if (v->c.tool[LORA_SPIN]) spin(v);
    if (!v->c.tool[LORA_WIENER]) return;
    if (px) wiener_find(v, px, v->taps);
    int on = 0;
    for (int i = 0; i < WTAPS; i++) on |= v->taps[i];
    if (!lorai_raw(v, on != 0)) return;
    for (int i = 0; i < WTAPS; i++) {
        int t = v->taps[i], z = lorai_golomb(v, t > 0 ? 2 * t - 1 : -2 * t);
        t = z & 1 ? (z + 1) / 2 : -(z / 2);
        if (abs(t) > 40) {
            v->s.error = 1;
            t = 0;
        }
        v->taps[i] = (int8_t)t;
    }
    wiener_apply(v);
}
