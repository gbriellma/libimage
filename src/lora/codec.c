/* codec.c - Whole frames */

#include "lora/lora_internal.h"

void lora_set_saving(lora_codec_t *v, int level) { v->saving = level < 0 ? 0 : level > 3 ? 3 : level; }
int lorai_kind_of(const lora_codec_t *v, int inter_frame, int count)
{
    int every = v->c.tool[LORA_KEY];
    return !inter_frame                                                  ? F_INTRA
           : every && count % every == 0                                 ? F_KEY
           : every && count % every == every / 2                         ? F_HALF
           : every % 4 == 0 && every && count % (every / 2) == every / 4 ? F_QUARTER
                                                                         : F_REST;
}

LORAI_HOT void lorai_accept(lora_codec_t *v, int inter_frame)
{
    uint8_t *t = v->ref;
    v->ref = v->cur;
    v->cur = t;
    memcpy(v->saved[v->bank], v->ctx, sizeof v->ctx);
    if (!inter_frame) memcpy(v->saved[1], v->ctx, sizeof v->ctx);
    memcpy(v->saved_mix, v->mix, sizeof v->mix);
    v->ready = 1;
    if (v->key || !inter_frame) memcpy(v->gold, v->ref, (size_t)(v->w * v->h));
    for (int m = 0; m < v->mw * v->mh && !v->s.dec; m++) {
        const block_t *b = &v->mb[m];
        int moves = b->intra || b->split || abs(b->mv[0][0]) > 2 || abs(b->mv[0][1]) > 2;
        v->calm[m] = (uint8_t)(!inter_frame || moves ? 0 : v->calm[m] < 200 ? v->calm[m] + 1 : 200);
    }
    v->count = inter_frame ? v->count + 1 : 1;
}

LORAI_HOT static void begin(lora_codec_t *v, int inter_frame)
{
    if (inter_frame) {
        v->bank = v->c.tool[LORA_BANKS] && lorai_kind_of(v, 1, v->count) < F_QUARTER;
        memcpy(v->ctx, v->saved[v->bank], sizeof v->ctx);
        memcpy(v->mix, v->saved_mix, sizeof v->mix);
        if (!v->s.dec)
            for (int i = 0; i < X_MAIN; i++) lorai_reprice(v, i);
        return;
    }
    v->bank = 0;
    for (int i = 0; i < M_SETS; i++)
        for (int j = 0; j < M_IN; j++) v->mix[i][j] = i == 0 || i == 1 || i == 5 ? 32768 : 19000;
    for (int i = 0; i < X_COUNT; i++) v->ctx[i][0] = v->ctx[i][1] = (uint16_t)(lorai_start_context[i] * 16);
    if (!v->s.dec)
        for (int i = 0; i < X_MAIN; i++) lorai_reprice(v, i);
    memset(v->taps, 0, sizeof v->taps);
}

LORAI_HOT void lorai_describe(const lora_codec_t *v, lora_info_t *info, int inter_frame, float psnr)
{
    if (!info) return;
    memset(info, 0, sizeof *info);
    info->psnr = psnr;
    info->step = v->step;
    info->intra = !inter_frame;
    for (int m = 0; m < v->mw * v->mh; m++) {
        const block_t *b = &v->mb[m];
        info->skipped += b->skip;
        info->intra_blocks += b->intra;
        info->split_blocks += b->split;
        info->gold_blocks += b->gold > 0;
        info->size16 += busy(b) && b->size == 2;
        info->size4 += busy(b) && b->size == 0;
    }
}

float lorai_factor(const lora_codec_t *v, int kind)
{
    return v->c.num[kind == F_INTRA     ? LORA_NUM_INTRA
                    : kind == F_KEY     ? LORA_NUM_KEY
                    : kind == F_HALF    ? LORA_NUM_HALF
                    : kind == F_QUARTER ? LORA_NUM_QUARTER
                                        : LORA_NUM_REST];
}

/* Codes a frame without making it the reference, so that it can be done again with another step.
 * Returns the bytes. */
int lorai_code_frame(lora_codec_t *v, const uint8_t *px, int inter_frame, float step, uint8_t *out,
                     int capacity, float *psnr)
{
    int index = 0, kind = lorai_kind_of(v, inter_frame, v->count);
    v->key = kind == F_KEY || (kind == F_HALF && v->c.tool[LORA_OFTEN]);
    step *= lorai_factor(v, kind);
    while (index < STEPS - 1 && lorai_steps[index] * 1.0443f < step) index++;
    v->index = index;
    lorai_set_step(v, index);
    v->s.dec = 0;
    begin(v, inter_frame);
    out[0] = (uint8_t)(v->key << 7 | inter_frame << 6 | index);
    lorai_start(&v->s, 0, out + 1, capacity - 1);
#if LORAI_SIMD_S3
    memcpy(v->tail, px + (v->h - MB) * v->w, (size_t)v->w * MB);
#endif
    for (int m = 0; m < v->mw * v->mh && !v->s.error; m++) lorai_encode_block(v, px, m, inter_frame);
    lorai_set_step(v, v->index);
    lorai_filters(v, px);
    int n = lorai_finish(&v->s);
    if (v->s.error) return -1;
    int64_t e = 0;
    for (int i = 0; i < v->w * v->h; i++) {
        int d = px[i] - v->cur[i];
        e += d * d;
    }
    *psnr = e ? (float)(10 * log10(65025.0 * v->w * v->h / (double)e)) : 99;
    return n + 1;
}

int lora_encode(lora_codec_t *v, const uint8_t *px, int intra_frame, float step, uint8_t *out, int capacity,
                lora_info_t *info)
{
    int inter_frame = v->ready && !intra_frame, n;
    float psnr;
    if (capacity < 16 || !(step > 0 && step < 1e4f)) return -1;
    v->ready = 0;
    n = lorai_code_frame(v, px, inter_frame, step, out, capacity, &psnr);
    if (n < 0) return -1;
    lorai_describe(v, info, inter_frame, psnr);
    lorai_accept(v, inter_frame);
    return n;
}

int lora_decode(lora_codec_t *v, const uint8_t *in, int size, lora_info_t *info)
{
    if (size < 1) {
        v->ready = 0;
        return -1;
    }
    int inter_frame = in[0] >> 6 & 1;
    if (inter_frame && !v->ready) return -1;
    v->ready = 0;
    v->key = in[0] >> 7;
    v->index = in[0] & 63;
    lorai_set_step(v, v->index);
    begin(v, inter_frame);
    lorai_start(&v->s, 1, (uint8_t *)in + 1, size - 1);
    for (int m = 0; m < v->mw * v->mh; m++) {
        lorai_code_block(v, m, inter_frame);
        if (v->s.error) return -1;
        lorai_draw(v, m, NULL);
    }
    lorai_set_step(v, v->index);
    lorai_filters(v, NULL);
    if (v->s.error) return -1;
    lorai_describe(v, info, inter_frame, 0);
    lorai_accept(v, inter_frame);
    return size;
}

void lora_lost(lora_codec_t *v) { v->ready = 0; }
const uint8_t *lora_picture(const lora_codec_t *v) { return v->ref; }

lora_codec_t *lora_open(const lora_config_t *c, int w, int h)
{
    lora_config_t best;
    if (!c) {
        lora_default_config(&best);
        c = &best;
    }
    const int32_t *t = c->tool;
    lorai_init();
    if (w < MB || h < MB || w > 352 || h > 352 || w % MB || h % MB || t[LORA_SIZES] < 1 ||
        t[LORA_SIZES] > 7 || !(t[LORA_SIZES] & 3) ||
        (t[LORA_TAPS] != 2 && t[LORA_TAPS] != 4 && t[LORA_TAPS] != 5 && t[LORA_TAPS] != 6) ||
        t[LORA_MERGE] < 1 || t[LORA_MERGE] > 4 || t[LORA_KEY] < 0 || t[LORA_KEY] > 250 ||
        t[LORA_DEBLOCK] < 0 || t[LORA_DEBLOCK] > 64 || t[LORA_SPIN] < 0 || t[LORA_SPIN] > 8 ||
        t[LORA_RANGE] < 1 || t[LORA_RANGE] > 16 || t[LORA_RATES] < 0 || t[LORA_RATES] > 3 ||
        (t[LORA_FINE] != 4 && t[LORA_FINE] != 8) || t[LORA_PRUNE] < 0 || t[LORA_PRUNE] > 64 ||
        t[LORA_BOTH] < 0 || t[LORA_BOTH] > 3 || t[LORA_MIX] < 0 || t[LORA_MIX] > 6 || t[LORA_ADAPT] < 0 ||
        t[LORA_ADAPT] > 8 || t[LORA_AREA] < 0 || t[LORA_AREA] > 2 || c->num[LORA_NUM_BIAS] > 0.4f)
        return NULL;
    static const uint8_t switches[] = {LORA_FULL,  LORA_CONTEXT, LORA_QUARTER, LORA_SPLIT,
                                       LORA_GOLD,  LORA_WIENER,  LORA_SQUARE,  LORA_PLANE,
                                       LORA_BANKS, LORA_MORE,    LORA_OFTEN},
                         factors[] = {LORA_NUM_INTRA, LORA_NUM_KEY, LORA_NUM_REST, LORA_NUM_HALF,
                                      LORA_NUM_QUARTER};
    for (int i = 0; i < (int)sizeof switches; i++)
        if (t[switches[i]] < 0 || t[switches[i]] > 1) return NULL;
    for (int i = 0; i < LORA_NUM_COUNT; i++)
        if (!(c->num[i] >= 0 && c->num[i] < 100)) return NULL;
    for (int i = 0; i < (int)sizeof factors; i++)
        if (c->num[factors[i]] < 0.05f) return NULL;
    lora_codec_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    size_t n = (size_t)w * (size_t)h;
    v->c = *c;
    v->w = w;
    v->h = h;
    v->mw = w / MB;
    v->mh = h / MB;
    v->ref = calloc(n + 32, 1);
    v->cur = calloc(n + 32, 1);
    v->gold = calloc(n + 32, 1); /* the vector instructions read beyond the end */
    v->tmp = calloc(t[LORA_WIENER] ? n : 1, 1);
    v->sum = calloc(t[LORA_SPIN] ? n : 1, sizeof *v->sum);
    v->nz = calloc(n / 16, 1);
    v->mb = calloc(n / 256, sizeof *v->mb);
    v->calm = calloc(n / 256, 1);
    v->work = calloc(2, sizeof *v->work);
    v->tail = calloc(LORAI_SIMD_S3 ? (size_t)w * MB + 32 : 1, 1);
    if (!v->ref || !v->cur || !v->gold || !v->tmp || !v->sum || !v->nz || !v->mb || !v->calm || !v->work ||
        !v->tail) {
        lora_close(v);
        return NULL;
    }
    for (int i = 0; i < 3; i++) lorai_set_kernel(&v->k[i], 4 << i);
    return v;
}

void lora_close(lora_codec_t *v)
{
    if (!v) return;
    free(v->ref);
    free(v->cur);
    free(v->gold);
    free(v->tmp);
    free(v->sum);
    free(v->nz);
    free(v->mb);
    free(v->calm);
    free(v->work);
    free(v->tail);
    free(v);
}
