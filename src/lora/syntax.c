/* syntax.c - What a macroblock says, written or read by the same code */

#include "lora/lora_internal.h"

LORAI_HOT static int code_levels(lora_codec_t *v, const kernel_t *k, int16_t *b, int class, int near)
{
    int n = k->n * k->n, base = X_BLOCK + class * B_COUNT, last = n - 1, ones = 0, before = 0,
        use = v->c.tool[LORA_CONTEXT], area = v->c.tool[LORA_AREA], count = 0;
    int16_t seen[257];
    seen[256] = 0;
    if (v->s.dec)
        memset(b, 0, sizeof(int16_t) * (size_t)n);
    else
        while (last >= 0 && !b[last]) last--;
    if (!lorai_bit(v, base + B_CBF + near, last >= 0)) return 0;
    for (int i = 0; i < n && !v->s.error; i++) {
        int near2 = area ? around_level(k, seen, i) : 0,
            set = area  ? (near2 > 2 ? 2 : near2)
                  : use ? (before & 1) + (before >> 1 & 1)
                        : 0,
            large = area > 1 ? (near2 > 3 ? 3 : near2) : ones;
        int p = k->place[i];
        if (i < n - 1 && !lorai_seen_twice(v, base + B_SIG + set * NPOS + p,
                                           X_SIG2 + (class * 4 + before) * NPOS + p, b[i] != 0)) {
            seen[i] = 0;
            before = before << 1 & 3;
            continue;
        }
        int end = i == n - 1 || lorai_seen_twice(v, base + B_LAST + p,
                                                 X_LAST2 + class * 16 + (count > 15 ? 15 : count), i == last),
            m = abs(b[i]), far = p < 7 ? p : 7;
        count++;
        if (!lorai_seen_twice(v, base + B_GT1 + large, X_GT12 + class * 8 + far, m > 1))
            m = 1;
        else if (!lorai_seen_twice(v, base + B_GT2 + large, X_GT22 + class * 8 + far, m > 2))
            m = 2;
        else
            m = lorai_code_large(v, base, m);
        if (m > 2000) {
            v->s.error = 1;
            m = 2000;
        }
        if (m > 1 && ones < 3) ones++;
        before = (before << 1 | 1) & 3;
        b[i] = (int16_t)(lorai_raw(v, b[i] < 0) ? -m : m);
        seen[i] = (int16_t)m;
        if (end) break;
    }
    return 1;
}

LORAI_HOT static int code_difference(lora_codec_t *v, int axis, int d)
{
    if (!lorai_bit(v, X_MVZ + axis, d != 0)) return 0;
    int m = abs(d), i = 0, neg = lorai_raw(v, d < 0);
    while (i < 7 && lorai_bit(v, X_MVM + 7 * axis + i, m - 1 > i)) i++;
    m = i < 7 ? i + 1 : lorai_golomb(v, m - 8) + 8;
    return neg ? -m : m;
}

LORAI_HOT float lorai_difference_cost(const lora_codec_t *v, int axis, int d)
{
    if (!d) return cost(v, X_MVZ + axis, 0);
    int m = abs(d);
    float r = 1 + cost(v, X_MVZ + axis, 1);
    for (int i = 0; i < 7; i++) {
        r += cost(v, X_MVM + 7 * axis + i, m - 1 > i);
        if (m - 1 <= i) return r;
    }
    return r + golomb_cost(m - 8);
}

LORAI_HOT float lorai_vector_cost(const lora_codec_t *v, int dx, int dy)
{
    int u = unit_of(v);
    return lorai_difference_cost(v, 0, dx / u) + lorai_difference_cost(v, 1, dy / u);
}

LORAI_HOT float lorai_merge_cost(const lora_codec_t *v, int i, int n)
{
    float r = 0;
    for (int j = 0; j < n - 1; j++) {
        r += cost(v, X_MERGE + j, i > j);
        if (i <= j) break;
    }
    return r;
}

/* The size of the transform is one of those allowed, coded in one or two decisions. */
LORAI_HOT static int code_size(lora_codec_t *v, int inter, int size)
{
    int set = v->c.tool[LORA_SIZES] & (inter ? 7 : 3), c = X_SIZE + 2 * inter;
    if (set == 7) {
        if (!lorai_bit(v, c, size != 1)) return 1;
        return lorai_bit(v, c + 1, size == 2) ? 2 : 0;
    }
    if (set == 3) return lorai_bit(v, c, size != 1) ? 0 : 1;
    if (set == 6) return lorai_bit(v, c, size != 1) ? 2 : 1;
    if (set == 5) return lorai_bit(v, c, size != 0) ? 2 : 0;
    return set >> 1;
}

LORAI_HOT float lorai_size_cost(const lora_codec_t *v, int inter, int size)
{
    int set = v->c.tool[LORA_SIZES] & (inter ? 7 : 3), c = X_SIZE + 2 * inter;
    if (set == 7) return size == 1 ? cost(v, c, 0) : cost(v, c, 1) + cost(v, c + 1, size == 2);
    if (set == 3 || set == 6) return cost(v, c, size != 1);
    return set == 5 ? cost(v, c, size != 0) : 0;
}

/* Codes or decodes everything of a macroblock; the pixels are not touched. */
LORAI_HOT void lorai_code_block(lora_codec_t *v, int m, int inter_frame)
{
    block_t *b = &v->mb[m];
    int x4 = m % v->mw * 4, y4 = m / v->mw * 4, unit = unit_of(v), px, py;
    if (v->s.dec) memset(b, 0, sizeof *b);
    if (inter_frame) {
        b->skip = (uint8_t)lorai_bit(v, X_SKIP + skips_around(v, m), b->skip);
        if (b->skip) {
            int16_t to[4][2];
            int n = lorai_candidates(v, m, to), i = 0;
            while (i < n - 1 && lorai_bit(v, X_MERGE + i, b->merge > i)) i++;
            b->merge = (uint8_t)i;
            for (int j = 0; j < 4; j++) memcpy(b->mv[j], to[i], sizeof to[i]);
            mark(v, x4, y4, 4, 0);
            return;
        }
        b->intra = (uint8_t)lorai_bit(v, X_INTRA, b->intra);
    } else
        b->intra = 1;
    if (!b->intra) {
        if (v->c.tool[LORA_GOLD])
            b->gold = (uint8_t)(lorai_bit(v,
                                          X_GOLD + (m % v->mw && v->mb[m - 1].gold) +
                                              (m >= v->mw && v->mb[m - v->mw].gold > 0),
                                          b->gold > 0)
                                    ? 1 + (v->c.tool[LORA_BOTH] ? lorai_bit(v, X_BOTH, b->gold == 2) : 0)
                                    : 0);
        if (v->c.tool[LORA_SPLIT] && b->gold < 2) b->split = (uint8_t)lorai_bit(v, X_SPLIT, b->split);
        for (int i = 0; i < (b->split ? 4 : 1); i++) {
            lorai_guess_motion(v, b, m, b->split ? i : -1, &px, &py);
            int dx = code_difference(v, 0, (b->mv[i][0] - px) / unit) * unit + px,
                dy = code_difference(v, 1, (b->mv[i][1] - py) / unit) * unit + py;
            if (abs(dx) > 1600 || abs(dy) > 1600) {
                v->s.error = 1;
                return;
            }
            for (int j = i; j < (b->split ? i + 1 : 4); j++) {
                b->mv[j][0] = (int16_t)dx;
                b->mv[j][1] = (int16_t)dy;
            }
        }
        if (b->gold == 2) {
            lorai_guess_motion(v, NULL, m, -1, &px, &py);
            int dx = code_difference(v, 0, (b->far[0] - px) / unit) * unit + px,
                dy = code_difference(v, 1, (b->far[1] - py) / unit) * unit + py;
            if (abs(dx) > 1600 || abs(dy) > 1600) {
                v->s.error = 1;
                return;
            }
            b->far[0] = (int16_t)dx;
            b->far[1] = (int16_t)dy;
        }
        b->coded = (uint8_t)lorai_bit(v, X_CODED + coded_around(v, m), b->coded);
        if (!b->coded) {
            mark(v, x4, y4, 4, 0);
            return;
        }
    }
    if (v->c.tool[LORA_ADAPT])
        b->finer = (int8_t)(lorai_bit(v, X_STEP, b->finer != 0)
                                ? 1 - 2 * lorai_bit(v, X_STEP + 1, b->finer < 0)
                                : 0);
    b->size = (uint8_t)code_size(v, !b->intra, b->size);
    const kernel_t *k = &v->k[b->size];
    int n = k->n, n4 = n / 4, class = b->size + 3 * !b->intra;
    for (int i = 0, at = 0; i < 16 / (n4 * n4) && !v->s.error; i++, at += n * n) {
        int bx = x4 + i % (4 / n4) * n4, by = y4 + i / (4 / n4) * n4;
        if (b->intra) {
            uint8_t *o = &b->modes[i];
            if (bx && by) {
                int hi = lorai_bit(v, X_MODE, *o >> 1);
                *o = (uint8_t)(hi << 1 | lorai_bit(v, X_MODE + 1 + hi, *o & 1));
            } else if (bx || by)
                *o = (uint8_t)(lorai_bit(v, X_MODE + 1, *o != P_DC) ? (bx ? P_LEFT : P_TOP) : P_DC);
        }
        mark(v, bx, by, n4, code_levels(v, k, v->levels + at, class, around(v, bx, by)));
    }
}

LORAI_HOT float lorai_mode_cost(const lora_codec_t *v, int left, int top, int mode)
{
    if (left && top) return cost(v, X_MODE, mode >> 1) + cost(v, X_MODE + 1 + (mode >> 1), mode & 1);
    return left || top ? cost(v, X_MODE + 1, mode != P_DC) : 0;
}
