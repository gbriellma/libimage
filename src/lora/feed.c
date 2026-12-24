/* feed.c - Camera frames that a computer sends through a serial port; layout in lora.h */

#include "libimage/lora.h"

typedef struct {
    const uint8_t *p, *end;
    uint32_t bits;
    int n, error;
} bits_t;
static void fill(bits_t *b)
{
    while (b->n <= 24 && b->p < b->end) {
        b->bits |= (uint32_t)*b->p++ << (24 - b->n);
        b->n += 8;
    }
}

static int take(bits_t *b, int n)
{
    if (!n) return 0;
    fill(b);
    if (b->n < n) {
        b->error = 1;
        return 0;
    }
    int v = (int)(b->bits >> (32 - n));
    b->bits <<= n;
    b->n -= n;
    return v;
}

static int zeros(bits_t *b) /* before the next 1, which is taken too */
{
    int count = 0;
    for (;;) {
        fill(b);
        if (b->bits) break;
        if (!b->n || count > 600) {
            b->error = 1;
            return 0;
        }
        count += b->n;
        b->n = 0;
    }
    int z = __builtin_clz(b->bits);
    b->bits <<= z;
    b->bits <<= 1;
    b->n -= z + 1;
    return count + z;
}

int lora_feed_decode(const uint8_t *in, int size, uint8_t *px, int w, int h)
{
    if (size < 1 || in[0] > 63 || w < 1 || h < 1) return -1;
    int step = 2 * in[0] + 1, most = 255 / step + (255 % step > in[0]), k = 0;
    bits_t b = {in + 1, in + size, 0, 0, 0};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *q = px + y * w + x;
            int left = x ? q[-1] : y ? q[-w] : 0, up = y ? q[-w] : left, corner = x && y ? q[-w - 1] : up;
            int low = left < up ? left : up, high = left < up ? up : left,
                guess = corner >= high  ? low
                        : corner <= low ? high
                                        : left + up - corner;
            if (x % 16 == 0) k = take(&b, 3);
            int z = zeros(&b) << k;
            z |= take(&b, k);
            int v = guess + (z & 1 ? -(z + 1) / 2 : z / 2);
            if (b.error || v < 0 || v > most) return -1;
            *q = (uint8_t)v;
        }
    if (step > 1)
        for (int i = 0; i < w * h; i++) {
            int v = px[i] * step;
            px[i] = (uint8_t)(v > 255 ? 255 : v);
        }
    return 0;
}
