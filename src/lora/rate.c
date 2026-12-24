/* rate.c - Step of each frame, for a radio that takes so many bytes */

#include "lora/lora_internal.h"

static float power(float x, float y) { return expf(y * logf(x)); }
/* Bytes of a frame are taken as size / step^1.3, with one size for each kind of frame, learned as they go
 * by. */
void lora_rate_start(lora_rate_t *r, float budget, float target, float floor)
{
    memset(r, 0, sizeof *r);
    r->budget = budget;
    r->target = target;
    r->floor = floor;
    r->step = 24 * power(225 / budget, 0.77f);
    r->horizon = 20;
    r->first = 8;
    r->pace = 1.2f;
}

int lora_encode_rate(lora_codec_t *v, lora_rate_t *r, const uint8_t *px, int intra_frame, int queued,
                     uint8_t *out, int capacity, lora_info_t *info)
{
    int inter_frame = v->ready && !intra_frame, kind = lorai_kind_of(v, inter_frame, v->count),
        every = v->c.tool[LORA_KEY], n = -1, tries, full = 0;
    float psnr = 0, step = r->step, low = 0;
    if (capacity < 16 || !(r->budget >= 1 && r->budget < 1e6f && r->step > 0 && r->floor < 60 &&
                           r->horizon >= 1 && r->first > 0 && r->pace > 1))
        return -1;
    if (inter_frame && r->size[F_REST] > 0) { /* the step that spends the budget over the next period */
        int period = every ? every : 8;
        static const float guess[5] = {0, 2.5f, 1.3f, 1.1f, 1};
        float need = 0;
        for (int i = 0; i < period; i++) {
            int k = lorai_kind_of(v, 1, i);
            need += r->size[k] > 0 ? r->size[k] : guess[k] * r->size[F_REST];
        }
        float have = (float)period * r->budget - ((float)queued - r->target) * (float)period / r->horizon;
        if (have < 0.25f * (float)period * r->budget) have = 0.25f * (float)period * r->budget;
        step = power(need / have, 1 / 1.3f);
        step = step > r->step * r->pace   ? r->step * r->pace
               : step * r->pace < r->step ? r->step / r->pace
                                          : step;
    }
    if (r->ceiling > 0 && step > r->ceiling) step = r->ceiling;
    step = step < 4 ? 4 : step > 300 ? 300 : step;
    v->ready = 0;
    for (tries = 1;; tries++) {
        n = lorai_code_frame(v, px, inter_frame, step, out, capacity, &psnr);
        if (n < 0 && tries < 16 && step < 300) { /* the memory is a harder limit than the floor */
            step = step * 1.4f < 300 ? step * 1.4f : 300;
            full = 1;
            continue;
        }
        if (n < 0 || tries >= 3 || full) break;
        if (psnr < r->floor && step * lorai_factor(v, kind) > 4) {
            low = 1;
            step *= power(10, (psnr - r->floor - 0.4f) / 14);
            continue;
        }
        if (!inter_frame && !low) { /* the first frame has several budgets */
            float aim = r->first * r->budget, ratio;
            if (aim > 0.8f * (float)capacity) aim = 0.8f * (float)capacity;
            ratio = (float)n / aim;
            if (ratio > 1.25f || (ratio < 0.7f && step > 8)) {
                step = step * power(ratio, 1 / 1.1f);
                step = step < 8 ? 8 : step;
                continue;
            }
        }
        break;
    }
    if (n < 0) return -1;
    float size = (float)n * power(step, 1.3f);
    r->size[kind] = r->size[kind] > 0 ? 0.5f * (r->size[kind] + size) : size;
    if (!inter_frame) {
        r->size[F_KEY] = r->size[F_HALF] = r->size[F_QUARTER] = 0;
        if (!r->size[F_REST]) r->size[F_REST] = 0.12f * size;
    }
    /* near the floor the step hardly grows */
    r->ceiling = r->floor > 0 && psnr < r->floor + 1.5f ? step * power(10, (psnr - r->floor) / 20) : 0;
    r->step = step;
    r->tries = tries;
    lorai_describe(v, info, inter_frame, psnr);
    lorai_accept(v, inter_frame);
    return n;
}
