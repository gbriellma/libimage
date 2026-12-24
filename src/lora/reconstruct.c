/* reconstruct.c - Pixels of a macroblock */

#include "lora/lora_internal.h"

LORAI_HOT void lorai_predict(const lora_codec_t *v, const block_t *b, int m, uint8_t *p)
{
    int x = m % v->mw * MB, y = m / v->mw * MB, taps = v->c.tool[LORA_TAPS];
    const uint8_t *q = b->gold == 1 ? v->gold : v->ref;
    if (b->gold == 2) {
        uint8_t o[256];
        lorai_motion(v, v->ref, MB, x, y, b->mv[0][0], b->mv[0][1], taps, p);
        lorai_motion(v, v->gold, MB, x, y, b->far[0], b->far[1], taps, o);
        for (int i = 0; i < 256; i++) p[i] = (uint8_t)((p[i] + o[i] + 1) >> 1);
        return;
    }
    if (!b->split) {
        lorai_motion(v, q, MB, x, y, b->mv[0][0], b->mv[0][1], taps, p);
        return;
    }
    for (int i = 0; i < 4; i++)
        lorai_motion(v, q, 8, x + (i & 1) * 8, y + (i >> 1) * 8, b->mv[i][0], b->mv[i][1], taps,
                     p + (i >> 1) * 8 * MB + (i & 1) * 8);
}

LORAI_HOT void lorai_add(uint8_t *q, int w, int n, const float *d)
{
    for (int r = 0; r < n; r++, q += w, d += n)
        for (int i = 0; i < n; i++) q[i] = clamp8((float)q[i] + d[i]);
}

/* Pixels of a macroblock from its levels. made: the prediction, if it is known. */
LORAI_HOT void lorai_draw(lora_codec_t *v, int m, const uint8_t *made)
{
    const block_t *b = &v->mb[m];
    const kernel_t *k = &v->k[b->size];
    int x = m % v->mw * MB, y = m / v->mw * MB, w = v->w, n = k->n;
    float d[256];
    if (v->c.tool[LORA_ADAPT]) lorai_set_step(v, v->index - b->finer * v->c.tool[LORA_ADAPT]);
    if (!b->intra) {
        uint8_t p[256];
        if (!made) {
            lorai_predict(v, b, m, p);
            made = p;
        }
        for (int r = 0; r < MB; r++) memcpy(v->cur + (y + r) * w + x, made + r * MB, MB);
        if (!b->coded) return;
    }
    for (int i = 0, at = 0; at < 256; i++, at += n * n) {
        int bx = x + i % (MB / n) * n, by = y + i / (MB / n) * n;
        uint8_t *q = v->cur + by * w + bx;
        if (b->intra) {
            int16_t p[64];
            lorai_intra(v, q, n, bx > 0, by > 0, b->modes[i], p);
            for (int j = 0; j < n * n; j++) q[j / n * w + j % n] = (uint8_t)p[j];
        }
        if (v->nz[by / 4 * (w / 4) + bx / 4]) {
            lorai_rebuild(v, k, v->levels + at, d);
            lorai_add(q, w, n, d);
        }
    }
}
