/* quantize.c - Levels with the least error and bits */

#include "lora/lora_internal.h"

LORAI_HOT static float large_cost(const lora_codec_t *v, int base, int m)
{
    if (!v->c.tool[LORA_MORE]) return golomb_cost(m - 3);
    float r = 0;
    for (int i = 0; i < MORE; i++) {
        r += cost(v, base + B_MORE + i, m > 3 + i);
        if (m <= 3 + i) return r;
    }
    return r + golomb_cost(m - 3 - MORE);
}

LORAI_HOT int lorai_code_large(lora_codec_t *v, int base, int m) /* a level of 3 or more */
{
    if (!v->c.tool[LORA_MORE]) return lorai_golomb(v, m - 3) + 3;
    for (int i = 0; i < MORE; i++)
        if (!lorai_bit(v, base + B_MORE + i, m > 3 + i)) return 3 + i;
    return lorai_golomb(v, m - 3 - MORE) + 3 + MORE;
}

LORAI_HOT static float magnitude_cost(const lora_codec_t *v, int base, int m, int ones)
{
    float r = 1 + cost(v, base + B_GT1 + ones, m > 1);
    if (m > 1) {
        r += cost(v, base + B_GT2 + ones, m > 2);
        if (m > 2) r += large_cost(v, base, m);
    }
    return r;
}

/* Levels with the least error + lambda * bits, one decision after the other; returns that cost.
 * all is the energy of the coefficients. */
LORAI_HOT float lorai_quantize(const lora_codec_t *v, const kernel_t *t, const float *y, float all, int class,
                               int near, int16_t *out)
{
    int n = t->n * t->n, base = X_BLOCK + class * B_COUNT, hi = n - 1, at = -1, end = 0, ones = 0, before = 0,
        use = v->c.tool[LORA_CONTEXT], area = v->c.tool[LORA_AREA];
    float step = v->step, half = 0.5f * step, l = v->lambda, inv = 1 / step, seen = 0,
          j = l * cost(v, base + B_CBF + near, 1), best;
    int16_t path[257];
    path[256] = 0;
    memset(out, 0, sizeof(int16_t) * (size_t)n);
    while (hi >= 0 && fabsf(y[t->scan[hi]]) < half) hi--;
    best = all + l * cost(v, base + B_CBF + near, 0);
    for (int i = 0; i <= hi && j < best; i++) { /* j: error and bits up to here */
        float a = fabsf(y[t->scan[i]]), e = a * a, zero = 1e30f, go = 1e30f;
        int near2 = area ? around_level(t, path, i) : 0,
            set = area  ? (near2 > 2 ? 2 : near2)
                  : use ? (before & 1) + (before >> 1 & 1)
                        : 0,
            large = area > 1 ? (near2 > 3 ? 3 : near2) : ones;
        int p = t->place[i], open = i < n - 1, sig = base + B_SIG + set * NPOS + p,
            k = a < half ? 0 : (int)(a * inv + 0.5f), pick = 0;
        if (open) zero = j + e + l * cost(v, sig, 0);
        seen += e;
        if (k > 2000) k = 2000;
        if (k > 0) {
            float on = j, last0 = 0, last1 = 0;
            if (open) {
                on += l * cost(v, sig, 1);
                last0 = l * cost(v, base + B_LAST + p, 0);
                last1 = l * cost(v, base + B_LAST + p, 1);
            }
            for (int c = 0; c < 2 && k > 0; c++, k--) {
                float d = a - value(v, k), q = on + d * d + l * magnitude_cost(v, base, k, large),
                      stop = q + last1 + all - seen;
                if (stop < best) {
                    best = stop;
                    at = i;
                    end = k;
                }
                if (q + last0 < go) {
                    go = q + last0;
                    pick = k;
                }
            }
        }
        if (go < zero)
            j = go;
        else {
            j = zero;
            pick = 0;
        }
        path[i] = (int16_t)pick;
        if (pick > 1 && ones < 3) ones++;
        before = (before << 1 | (pick > 0)) & 3;
    }
    for (int i = 0; i <= at; i++) {
        int k = i == at ? end : path[i];
        out[i] = (int16_t)(y[t->scan[i]] < 0 ? -k : k);
    }
    return best;
}

LORAI_HOT void lorai_rebuild(const lora_codec_t *v, const kernel_t *k, const int16_t *b, float *d)
{
    float y[256];
    int n = k->n * k->n;
    memset(y, 0, sizeof(float) * (size_t)n);
    for (int i = 0; i < n; i++)
        if (b[i]) y[k->scan[i]] = b[i] > 0 ? value(v, b[i]) : -value(v, -b[i]);
    lorai_inverse(k, y, d);
}

LORAI_HOT void lorai_set_step(lora_codec_t *v, int index)
{
    index = index < 0 ? 0 : index > STEPS - 1 ? STEPS - 1 : index;
    v->step = lorai_steps[index];
    v->lambda = v->c.num[LORA_NUM_LAMBDA] * v->step * v->step;
    v->root = sqrtf(v->lambda);
    v->bias = v->c.num[LORA_NUM_BIAS];
}
