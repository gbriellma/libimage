/* encoder.c - Choices of the encoder for a macroblock */

#include "lora/lora_internal.h"

LORAI_HOT static float encode_levels(const lora_codec_t *v, const kernel_t *k, const float *d, int class,
                                     int near, int16_t *b)
{
    float y[256], e = 0;
    int n = k->n * k->n;
    for (int i = 0; i < n; i += 4)
        e += d[i] * d[i] + d[i + 1] * d[i + 1] + d[i + 2] * d[i + 2] + d[i + 3] * d[i + 3];
    if (e < 0.5f * v->step * v->step) { /* no level would pay for its bits */
        memset(b, 0, sizeof(int16_t) * (size_t)n);
        return e + v->lambda * cost(v, X_BLOCK + class * B_COUNT + B_CBF + near, 0);
    }
    lorai_forward(k, d, y);
    return lorai_quantize(v, k, y, e, class, near, b);
}

LORAI_HOT static int filled(const int16_t *b, int n)
{
    for (int i = 0; i < n; i++)
        if (b[i]) return 1;
    return 0;
}

LORAI_HOT static void minus(const uint8_t *s, int w, const uint8_t *p, int n, float *d)
{
    for (int r = 0; r < n; r++, s += w, p += MB)
        for (int i = 0; i < n; i++) *d++ = (float)(s[i] - p[i]);
}

LORAI_HOT static float try_intra(lora_codec_t *v, const uint8_t *px, int m, int size, int16_t *levels,
                                 uint8_t *modes, float stop)
{
    const kernel_t *k = &v->k[size];
    int n = k->n, n4 = n / 4, w = v->w, x = m % v->mw * MB, y = m / v->mw * MB;
    float total = v->lambda * lorai_size_cost(v, 0, size);
    for (int i = 0; i < 16 / (n4 * n4) && total < stop; i++) {
        int bx = x + i % (MB / n) * n, by = y + i / (MB / n) * n, near = around(v, bx / 4, by / 4), pick = 0;
        const uint8_t *s = px + by * w + bx;
        uint8_t *q = v->cur + by * w + bx;
        int16_t p[P_COUNT][64], b[64];
        float d[64], best = 1e30f;
        for (int o = 0; o < P_COUNT; o++) {
            if (!allowed(o, bx > 0, by > 0)) continue;
            lorai_intra(v, q, n, bx > 0, by > 0, o, p[o]);
            float j = lorai_mode_cost(v, bx > 0, by > 0, o);
            if (v->c.tool[LORA_FULL]) {
                for (int r = 0; r < n * n; r++) d[r] = (float)(s[r / n * w + r % n] - p[o][r]);
                j = v->lambda * j + encode_levels(v, k, d, size, near, b);
                if (j < best) {
                    best = j;
                    pick = o;
                    memcpy(levels + i * n * n, b, sizeof(int16_t) * (size_t)(n * n));
                }
            } else {
                int e = 0;
                for (int r = 0; r < n * n; r++) e += abs(s[r / n * w + r % n] - p[o][r]);
                j = (float)e + v->root * j;
                if (j < best) {
                    best = j;
                    pick = o;
                }
            }
        }
        if (!v->c.tool[LORA_FULL]) {
            for (int r = 0; r < n * n; r++) d[r] = (float)(s[r / n * w + r % n] - p[pick][r]);
            best = v->lambda * lorai_mode_cost(v, bx > 0, by > 0, pick) +
                   encode_levels(v, k, d, size, near, levels + i * n * n);
        }
        total += best;
        modes[i] = (uint8_t)pick;
        int on = filled(levels + i * n * n, n * n);
        mark(v, bx / 4, by / 4, n4, on);
        for (int r = 0; r < n * n; r++) q[r / n * w + r % n] = (uint8_t)p[pick][r];
        if (on) {
            lorai_rebuild(v, k, levels + i * n * n, d);
            lorai_add(q, w, n, d);
        }
    }
    return total;
}

static void (*helper_start)(void (*job)(void *), void *);
static void (*helper_wait)(void);
void lora_set_helper(void (*start_job)(void (*job)(void *), void *), void (*wait)(void))
{
    helper_start = start_job;
    helper_wait = wait;
}

/* Residual of a prediction with each size of transform. b has the motion; base is the cost of saying it. */
LORAI_HOT static void try_inter(work_t *k, const block_t *b, float base)
{
    const lora_codec_t *v = k->v;
    int set = v->c.tool[LORA_SIZES], near = coded_around(v, k->m);
    int16_t levels[256];
    float d[256];
    uint8_t *p = k->made[k->p == k->made[0]]; /* the one that is not the best so far */
    lorai_predict(v, b, k->m, p);
    float e = lorai_square_error(k->s, v->w, p);
    if (v->c.tool[LORA_BOTH] > 1 && !b->split && b->gold < 2) {
        memcpy(k->one, p, sizeof k->one);
        k->error = e;
    }
    float j = base + e + v->lambda * cost(v, X_CODED + near, 0);
    if (j < k->best) {
        k->best = j;
        k->win = *b;
        k->p = p;
    }
    if (e < 256 * v->step * v->step * 0.01f) return;
    base += v->lambda * cost(v, X_CODED + near, 1);
    int prune = set & 2 ? v->c.tool[LORA_PRUNE] : 0, held = 64;
    /* 8x8 first: what it leaves says whether the others are worth trying */
    for (int turn = 0; turn < 3; turn++) {
        int t = turn == 0 ? 1 : turn == 1 ? 2 : 0;
        const kernel_t *f = &v->k[t];
        int n = f->n, n4 = n / 4, any = 0;
        if (!(set >> t & 1) || (prune && turn && !held) || (prune > 1 && t == 2 && held > 4 * prune) ||
            (prune > 1 && t == 0 && held < 2))
            continue;
        j = base + v->lambda * lorai_size_cost(v, 1, t);
        for (int i = 0; i < 16 / (n4 * n4) && j < k->best; i++) {
            int ox = i % (MB / n) * n, oy = i / (MB / n) * n, on;
            uint8_t *q = k->nz + 6 + oy / 4 * 5 + ox / 4;
            minus(k->s + oy * v->w + ox, v->w, p + oy * MB + ox, n, d);
            j += encode_levels(v, f, d, t + 3, q[-1] + q[-5], levels + i * n * n);
            on = filled(levels + i * n * n, n * n);
            any |= on;
            for (int r = 0; r < n4; r++) memset(q + 5 * r, on, (size_t)n4);
        }
        if (t == 1) {
            if (!any) held = 0;
            else if (j < k->best) { /* otherwise it stopped before the end, and not all levels are there */
                held = 0;
                for (int i = 0; i < 256; i++) held += levels[i] != 0;
            }
        }
        if (j >= k->best || !any) continue;
        k->best = j;
        k->win = *b;
        k->p = p;
        k->win.coded = 1;
        k->win.size = (uint8_t)t;
        memcpy(k->levels, levels, sizeof levels);
    }
}

LORAI_HOT static void try_reference(void *job)
{
    work_t *k = job;
    const lora_codec_t *v = k->v;
    int m = k->m, gx, gy, w = v->w, golds = v->c.tool[LORA_GOLD], x4 = m % v->mw * 4, y4 = m / v->mw * 4;
    const uint8_t *ref = k->gold ? v->gold : v->ref;
    float enough = 256 * v->step * v->step * v->c.num[LORA_NUM_EXIT], side = k->open, whole;
    block_t now;
    memset(&now, 0, sizeof now);
    now.gold = (uint8_t)k->gold;
    memset(k->nz, 0, sizeof k->nz);
    for (int i = 0; i < 4; i++) {
        if (x4) k->nz[5 + 5 * i] = v->nz[(y4 + i) * (w / 4) + x4 - 1];
        if (y4) k->nz[1 + i] = v->nz[(y4 - 1) * (w / 4) + x4 + i];
    }
    if (golds)
        side += v->lambda *
                (cost(v,
                      X_GOLD + (m % v->mw && v->mb[m - 1].gold) + (m >= v->mw && v->mb[m - v->mw].gold > 0),
                      k->gold) +
                 (k->gold && v->c.tool[LORA_BOTH] ? cost(v, X_BOTH, 0) : 0));
    lorai_guess_motion(v, NULL, m, -1, &gx, &gy);
    whole = lorai_search(v, &now, k->s, ref, m, -1, gx, gy, now.mv[0]);
    for (int q = 1; q < 4; q++) memcpy(now.mv[q], now.mv[0], sizeof now.mv[0]);
    memcpy(k->whole, now.mv[0], sizeof k->whole);
    int split = v->c.tool[LORA_SPLIT] && v->saving < 3;
    float pick = v->c.num[LORA_NUM_PICK],
          one = side + v->lambda * (lorai_vector_cost(v, now.mv[0][0] - gx, now.mv[0][1] - gy) +
                                    (v->c.tool[LORA_SPLIT] ? cost(v, X_SPLIT, 0) : 0));
    if (pick == 0 || !split || whole < 2 * enough) {
        try_inter(k, &now, one);
        if (k->best < 2 * enough || !split) return;
        pick = 0;
    }
    block_t alone = now;
    float bits = cost(v, X_SPLIT, 1), parts = (v->c.tool[LORA_SQUARE] ? v->lambda : v->root) * bits;
    now.split = 1;
    for (int q = 0; q < 4; q++) {
        int qx, qy;
        lorai_guess_motion(v, &now, m, q, &qx, &qy);
        parts += lorai_search(v, &now, k->s + (q >> 1) * 8 * w + (q & 1) * 8, ref, m, q, qx, qy, now.mv[q]);
        bits += lorai_vector_cost(v, now.mv[q][0] - qx, now.mv[q][1] - qy);
    }
    if (pick > 0 && parts >= pick * whole) try_inter(k, &alone, one);
    if (parts < whole) try_inter(k, &now, side + v->lambda * bits);
}

LORAI_HOT void lorai_encode_block(lora_codec_t *v, const uint8_t *px, int m, int inter_frame)
{
    work_t *work = v->work;
    block_t *b = &v->mb[m], win;
    const uint8_t *made = NULL;
    uint8_t copies[2][256];
    int x = m % v->mw * MB, y = m / v->mw * MB, w = v->w;
    const uint8_t *s = px + y * w + x;
#if LORAI_SIMD_S3
    if (y == v->h - MB) s = v->tail + x; /* the vector instructions read beyond the last block */
#endif
    int16_t levels[256];
    int kind = lorai_kind_of(v, inter_frame, v->count), finer = !v->c.tool[LORA_ADAPT] || !inter_frame ? 0
                                                                : v->calm[m] >= 3 && kind < F_QUARTER  ? 1
                                                                : v->calm[m] == 0 && kind < F_QUARTER  ? -1
                                                                                                       : 0;
    lorai_set_step(v, v->index - finer * v->c.tool[LORA_ADAPT]);
    float best = 1e30f, enough = 256 * v->step * v->step * v->c.num[LORA_NUM_EXIT];
    memset(&win, 0, sizeof win);
    if (inter_frame) {
        int16_t to[4][2];
        int n = lorai_candidates(v, m, to), ctx = X_SKIP + skips_around(v, m), golds = v->c.tool[LORA_GOLD];
        float error = 1e30f;
        if (m % v->mw == 0)
            for (int i = 0; i < 64; i++) {
                v->bits[0][i] = lorai_difference_cost(v, 0, i);
                v->bits[1][i] = lorai_difference_cost(v, 1, i);
            }
        for (int i = 0; i < n; i++) {
            uint8_t *p = copies[made == copies[0]];
            lorai_motion(v, v->ref, MB, x, y, to[i][0], to[i][1], v->c.tool[LORA_TAPS], p);
            float e = lorai_square_error(s, w, p),
                  j = e + v->lambda * (cost(v, ctx, 1) + lorai_merge_cost(v, i, n));
            if (j < best) {
                best = j;
                error = e;
                made = p;
                memset(&win, 0, sizeof win);
                win.skip = 1;
                win.merge = (uint8_t)i;
                for (int q = 0; q < 4; q++) memcpy(win.mv[q], to[i], sizeof to[i]);
            }
        }
        if (error < enough) goto done; /* nothing worth looking for */
        for (int g = 0; g <= golds; g++) {
            work_t *k = &work[g];
            k->v = v;
            k->s = s;
            k->m = m;
            k->gold = g;
            k->best = best;
            k->win = win;
            k->p = NULL;
            k->error = 0;
            k->open = v->lambda * (cost(v, ctx, 0) + cost(v, X_INTRA, 0));
        }
        if (golds && helper_start) {
            helper_start(try_reference, &work[1]);
            try_reference(&work[0]);
            helper_wait();
        } else {
            try_reference(&work[0]);
            if (golds) try_reference(&work[1]);
        }
        work_t *k = &work[golds && work[1].best < work[0].best];
        int both = v->c.tool[LORA_BOTH] && v->saving < 1 && golds && k->best > 2 * enough;
        if (both && v->c.tool[LORA_BOTH] > 1) {
            /* only if the mean of the two predictions is clearly closer than each of them */
            const uint8_t *a = work[0].one, *b = work[1].one;
            int e = 0;
            both = work[0].error > 0 && work[1].error > 0;
            if (both)
                for (int r = 0; r < MB; r++)
                    for (int i = 0; i < MB; i++) {
                        int d = s[r * w + i] - ((a[r * MB + i] + b[r * MB + i] + 1) >> 1);
                        e += d * d;
                    }
            both = both && (float)e < (v->c.tool[LORA_BOTH] > 2 ? 0.75f : 0.9f) *
                                          (work[0].error < work[1].error ? work[0].error : work[1].error);
        }
        if (both) { /* the mean of both references */
            block_t now;
            int gx, gy,
                gctx = X_GOLD + (m % v->mw && v->mb[m - 1].gold) + (m >= v->mw && v->mb[m - v->mw].gold > 0);
            memset(&now, 0, sizeof now);
            now.gold = 2;
            memcpy(now.far, work[1].whole, sizeof now.far);
            for (int q = 0; q < 4; q++) memcpy(now.mv[q], work[0].whole, sizeof now.mv[0]);
            lorai_guess_motion(v, NULL, m, -1, &gx, &gy);
            try_inter(k, &now,
                      k->open + v->lambda * (cost(v, gctx, 1) + cost(v, X_BOTH, 1) +
                                             lorai_vector_cost(v, now.mv[0][0] - gx, now.mv[0][1] - gy) +
                                             lorai_vector_cost(v, now.far[0] - gx, now.far[1] - gy)));
        }
        best = k->best;
        win = k->win;
        if (k->p) made = k->p;
        if (win.coded) memcpy(v->levels, k->levels, sizeof k->levels);
        if (best < 2 * enough) goto done;
        best -= v->lambda * (cost(v, ctx, 0) + cost(v, X_INTRA, 1));
        if (best < 3 * enough || best < v->c.num[LORA_NUM_GATE] * lorai_contrast(s, w)) goto done;
    }
    for (int t = 1; t >= 0; t--) {
        uint8_t modes[16] = {0};
        if (!((v->c.tool[LORA_SIZES] & 3) >> t & 1)) continue;
        float j = try_intra(v, px, m, t, levels, modes, best);
        if (j >= best) continue;
        best = j;
        made = NULL;
        memset(&win, 0, sizeof win);
        win.intra = 1;
        win.size = (uint8_t)t;
        memcpy(win.modes, modes, sizeof modes);
        memcpy(v->levels, levels, sizeof levels);
    }
done:
    win.finer = (int8_t)finer;
    *b = win;
    lorai_code_block(v, m, inter_frame); /* also leaves the marks of the levels */
    lorai_draw(v, m, made);
}
