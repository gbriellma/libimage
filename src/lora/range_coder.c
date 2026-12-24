/* range_coder.c - Adaptive binary range coder */

#include "lora/lora_internal.h"

LORAI_HOT static void shift_low(coder_t *s)
{
    if ((uint32_t)s->low < 0xFF000000u || (s->low >> 32)) {
        int carry = (int)(s->low >> 32);
        if (s->bytes + s->pending + 1 > s->limit) {
            s->error = 1;
            return;
        }
        if (s->cache >= 0) s->buf[s->bytes++] = (uint8_t)(s->cache + carry);
        for (; s->pending; s->pending--) s->buf[s->bytes++] = (uint8_t)(0xFF + carry);
        s->cache = (int)((s->low >> 24) & 0xFF);
    } else
        s->pending++;
    s->low = (s->low & 0x00FFFFFFu) << 8;
}

LORAI_HOT static uint8_t next_byte(coder_t *s)
{
    uint8_t b = s->bytes < s->limit ? s->buf[s->bytes] : 0;
    s->bytes++;
    return b;
}

LORAI_HOT static void renew(coder_t *s)
{
    while (s->range < 1u << 24) {
        s->range <<= 8;
        if (s->dec)
            s->code = s->code << 8 | next_byte(s);
        else
            shift_low(s);
    }
}

/* Two estimates of 16 bits of the probability of a zero; the mean is used, in 12 bits. */
LORAI_HOT static int chance(const uint16_t *p)
{
    int m = (p[0] + p[1]) >> 5;
    return m < 32 ? 32 : m > 4064 ? 4064 : m;
}

LORAI_HOT void lorai_reprice(lora_codec_t *v, int ctx)
{
    int p = chance(v->ctx[ctx]);
    v->price[ctx][0] = lorai_bit_table[p >> 5];
    v->price[ctx][1] = lorai_bit_table[(4096 - p) >> 5];
}

LORAI_HOT static void learn(uint16_t *p, int b, int fast, int slow)
{
    if (!b) {
        p[0] = (uint16_t)(p[0] + ((65535 - p[0]) >> fast));
        p[1] = (uint16_t)(p[1] + ((65535 - p[1]) >> slow));
    } else {
        p[0] = (uint16_t)(p[0] - (p[0] >> fast));
        p[1] = (uint16_t)(p[1] - (p[1] >> slow));
    }
}

/* A decision seen by one or two contexts (other < 0: one). The weights of the estimates follow what they get
 * right. */
LORAI_HOT static int mixed(lora_codec_t *v, int ctx, int other, int b)
{
    coder_t *s = &v->s;
    uint16_t *p = v->ctx[ctx], *q = other < 0 ? NULL : v->ctx[other];
    int32_t *w = v->mix[lorai_set_of[ctx]];
    int in[M_IN], n = q ? 4 : 2, rate = 14 - v->c.tool[LORA_MIX], sum = 0;
    in[0] = lorai_stretch[p[0] >> 4];
    in[1] = lorai_stretch[p[1] >> 4];
    if (q) {
        in[2] = lorai_stretch[q[0] >> 4];
        in[3] = lorai_stretch[q[1] >> 4];
    }
    for (int i = 0; i < n; i++) sum += w[i] * in[i];
    sum = (sum >> 16) + 2048;
    int m = lorai_squash[sum < 0 ? 0 : sum > 4095 ? 4095 : sum];
    m = m < 16 ? 16 : m > 4080 ? 4080 : m;
    uint32_t bound = (s->range >> 12) * (uint32_t)m;
    if (s->dec) b = s->code >= bound;
    if (!b)
        s->range = bound;
    else {
        if (s->dec)
            s->code -= bound;
        else
            s->low += bound;
        s->range -= bound;
    }
    int e = (b ? 0 : 4096) - m;
    for (int i = 0; i < n; i++) {
        int x = w[i] + ((e * in[i]) >> rate);
        w[i] = x > 120000 ? 120000 : x < -120000 ? -120000 : x;
    }
    learn(p, b, 4, 7);
    if (q) learn(q, b, 4, 7);
    renew(s);
    if (!s->dec) lorai_reprice(v, ctx);
    return b;
}

LORAI_HOT int lorai_bit(lora_codec_t *v, int ctx, int b)
{
    if (v->c.tool[LORA_MIX]) return mixed(v, ctx, -1, b);
    coder_t *s = &v->s;
    uint16_t *p = v->ctx[ctx];
    int fast = 4 + (v->c.tool[LORA_RATES] == 2),
        slow = v->c.tool[LORA_RATES] ? 7 - (v->c.tool[LORA_RATES] == 3) : 4;
    uint32_t bound = (s->range >> 12) * (uint32_t)chance(p);
    if (s->dec) b = s->code >= bound;
    if (!b) {
        s->range = bound;
        p[0] = (uint16_t)(p[0] + ((65535 - p[0]) >> fast));
        p[1] = (uint16_t)(p[1] + ((65535 - p[1]) >> slow));
    } else {
        if (s->dec)
            s->code -= bound;
        else
            s->low += bound;
        s->range -= bound;
        p[0] = (uint16_t)(p[0] - (p[0] >> fast));
        p[1] = (uint16_t)(p[1] - (p[1] >> slow));
    }
    renew(s);
    if (!s->dec) lorai_reprice(v, ctx);
    return b;
}

LORAI_HOT int lorai_seen_twice(lora_codec_t *v, int ctx, int other, int b)
{
    return v->c.tool[LORA_MIX] ? mixed(v, ctx, other, b) : lorai_bit(v, ctx, b);
}

LORAI_HOT int lorai_raw(lora_codec_t *v, int b)
{
    coder_t *s = &v->s;
    s->range >>= 1;
    if (s->dec) {
        b = s->code >= s->range;
        if (b) s->code -= s->range;
    } else if (b)
        s->low += s->range;
    renew(s);
    return b;
}

LORAI_HOT int lorai_golomb(lora_codec_t *v, int x)
{
    int n = 0, r = 1;
    if (!v->s.dec)
        while ((x + 1) >> (n + 1)) n++;
    for (int i = 0;; i++) {
        if (!lorai_raw(v, i < n)) {
            n = i;
            break;
        }
        if (i > 14) {
            v->s.error = 1;
            return 0;
        }
    }
    while (n--) r = r << 1 | lorai_raw(v, (x + 1) >> n & 1);
    return r - 1;
}

LORAI_HOT void lorai_start(coder_t *s, int dec, uint8_t *buf, int size)
{
    memset(s, 0, sizeof *s);
    s->dec = dec;
    s->buf = buf;
    s->limit = size;
    s->range = 0xFFFFFFFFu;
    s->cache = -1;
    if (dec)
        for (int i = 0; i < 4; i++) s->code = s->code << 8 | next_byte(s);
}

LORAI_HOT int lorai_finish(coder_t *s) /* the decoder guesses the zeros of the end */
{
    for (int n = 24; n >= 0; n -= 8) {
        uint64_t mask = (1ull << n) - 1, x = (s->low + mask) & ~mask;
        if (x < s->low + s->range) {
            s->low = x;
            break;
        }
    }
    for (int i = 0; i < 5; i++) shift_low(s);
    int n = s->bytes;
    while (n > 0 && !s->buf[n - 1]) n--;
    return n;
}
