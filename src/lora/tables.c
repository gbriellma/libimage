/* tables.c - Tables made at the start, and the initial probabilities */

#include "lora/lora_internal.h"

float lorai_bit_table[129], lorai_steps[STEPS];
int16_t lorai_stretch[4096], lorai_squash[4096]; /* ln(p / (1 - p)) in 1/256, and back to 1/4096 */
uint8_t lorai_set_of[X_COUNT];                   /* weights that each decision uses */
static int ready;

void lorai_init(void)
{
    if (ready) return;
#if LORAI_SIMD_S3
    lorai_squares_s3_init();
#endif
    for (int i = 0; i <= 128; i++) lorai_bit_table[i] = (float)-log2((i ? i : 0.5) / 128.0);
    for (int i = 0; i < STEPS; i++) lorai_steps[i] = (float)(4.0 * pow(2.0, i / 8.0));
    for (int i = 0; i < 4096; i++) {
        double p = (i ? i : 0.5) / 4096.0, s = 256 * log(p / (1 - p));
        lorai_stretch[i] = (int16_t)lround(s > 2047 ? 2047 : s < -2047 ? -2047 : s);
        lorai_squash[i] = (int16_t)lround(4096 / (1 + exp(-(i - 2048) / 256.0)));
    }
    for (int i = X_BLOCK; i < X_STEP; i++) {
        int b = (i - X_BLOCK) % B_COUNT;
        lorai_set_of[i] = b < B_SIG ? 1 : b < B_LAST ? 2 : b < B_GT1 ? 3 : b < B_MORE ? 4 : 5;
    }
    ready = 1;
}

int lora_context_count(void) { return X_COUNT; }
void lora_set_contexts(const uint16_t *p, int count)
{
    if (count == X_COUNT) memcpy(lorai_start_context, p, sizeof lorai_start_context);
}

void lora_get_contexts(const lora_codec_t *v, uint16_t *p)
{
    for (int i = 0; i < X_COUNT; i++) p[i] = (uint16_t)((v->ctx[i][0] + v->ctx[i][1]) / 32);
}
