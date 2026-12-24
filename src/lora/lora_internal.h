/* lora_internal.h - Shared by the modules of the LoRa video codec */

#ifndef LIMG_LORA_INTERNAL_H
#define LIMG_LORA_INTERNAL_H

#include "libimage/lora.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* What the decoder computes is integer, or single precision without fused
 * operations: every machine gets the same picture. */
#ifdef __FAST_MATH__
#error "the LoRa codec needs exact single precision: build it without -ffast-math"
#endif

/* Both cores of an ESP32 run this: from RAM it does not wait for the flash. */
#if defined(ESP_PLATFORM) && defined(__XTENSA__)
#include "sdkconfig.h"
#define LORAI_HOT __attribute__((section(".iram1.lora")))
#define LORAI_RAM __attribute__((section(".dram1.lora")))
#else
#define LORAI_HOT
#define LORAI_RAM
#endif

/* Vector instructions of the ESP32-S3 (squares_s3.c) */
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
#define LORAI_SIMD_S3 1
void lorai_squares_s3_init(void);
int lorai_squares_s3(const uint8_t *s, int w, const uint8_t *q, int u, int n, int fx, int fy);
#else
#define LORAI_SIMD_S3 0
#endif

/* ========== Types ========== */

/* Sizes, intra modes, and where the probabilities of each decision are */
enum { MB = 16, NPOS = 22, STEPS = 64, WTAPS = 5 };
enum { P_DC, P_LEFT, P_TOP, P_GRADIENT, P_COUNT };
enum {
    X_SKIP = 0,
    X_INTRA = 3,
    X_SIZE = 4,
    X_CODED = 8,
    X_MODE = 11,
    X_MVZ = 14,
    X_MVM = 16,
    X_SPLIT = 30,
    X_MERGE = 31,
    X_GOLD = 34,
    X_BOTH = 37,
    X_BLOCK = 38,
    B_CBF = 0,
    B_SIG = 3,
    B_LAST = B_SIG + 3 * NPOS,
    B_GT1 = B_LAST + NPOS,
    B_GT2 = B_GT1 + 4,
    B_MORE = B_GT2 + 4,
    MORE = 6,
    B_COUNT = B_MORE + MORE,
    X_STEP = X_BLOCK + 6 * B_COUNT,
    X_MAIN = X_STEP + 2,
    X_SIG2 = X_MAIN, /* a second view of the same decisions */
    X_LAST2 = X_SIG2 + 6 * 4 * NPOS,
    X_GT12 = X_LAST2 + 6 * 16,
    X_GT22 = X_GT12 + 6 * 8,
    X_COUNT = X_GT22 + 6 * 8,
    M_SETS = 6, /* classes: 3 sizes, intra or inter */
    M_IN = 4
};
typedef struct {
    uint8_t skip, intra, size, coded, split, gold, merge, modes[16];
    int8_t finer;
    int16_t mv[4][2], far[2]; /* in quarters of a pixel; far: in the second reference, for the mean (gold = 2) */
} block_t;

typedef struct {
    int dec, error, limit, bytes, cache, pending;
    uint8_t *buf;
    uint32_t range, code;
    uint64_t low;
} coder_t;

typedef struct {
    int n;
    float fwd[256], inv[256];
    uint8_t scan[256], place[256];
    uint16_t left[256], top[256]; /* index of the neighbours in the scan, 256 if none */
} kernel_t;

/* One reference tried on one macroblock. Two of these can run at the same time, one in each core. */
typedef struct lorai_work work_t;

struct lora_codec {
    lora_config_t c;
    int w, h, mw, mh, ready, index, count, key, bank, saving;
    float step, lambda, root, bias;
    kernel_t k[3];
    uint8_t *ref, *cur, *gold, *nz;
    block_t *mb;
    uint8_t *calm; /* frames since each macroblock changed; only in the encoder */
    int16_t levels[256];
    int8_t taps[WTAPS];
    uint16_t ctx[X_COUNT][2], saved[2][X_COUNT][2];
    int32_t mix[M_SETS][M_IN], saved_mix[M_SETS][M_IN]; /* weights, 65536 = 1 */
    coder_t s;
    uint16_t *sum;
    uint8_t *tmp;
    float price[X_MAIN][2]; /* bits of each decision with the probabilities of now; only in the encoder */
    uint8_t *tail;     /* last row of macroblocks of the input, with room after it; only with LORAI_SIMD_S3 */
    work_t *work;      /* two */
    float bits[2][64]; /* cost of each difference of motion, in the search */
};

struct lorai_work {
    lora_codec_t *v;
    const uint8_t *s;
    int m, gold;
    float open, best; /* open: bits of saying that it is not a copy */
    block_t win;
    uint8_t *p;
    uint8_t made[2][256], one[256];
    float error;
    int16_t levels[256], whole[2];
    uint8_t nz[25]; /* marks of this macroblock, with those around it */
};

/* Kinds of frames, which have their own step */
enum { F_INTRA, F_KEY, F_HALF, F_QUARTER, F_REST };

/* ========== Tables ========== */

extern uint16_t lorai_start_context[X_COUNT];
extern float lorai_bit_table[129], lorai_steps[STEPS];
extern int16_t lorai_stretch[4096], lorai_squash[4096]; /* ln(p / (1 - p)) in 1/256, and back to 1/4096 */
extern uint8_t lorai_set_of[X_COUNT];                   /* weights that each decision uses */

/* ========== Modules ========== */

/* tables.c */
void lorai_init(void);

/* range_coder.c */
void lorai_reprice(lora_codec_t *v, int ctx);
int lorai_bit(lora_codec_t *v, int ctx, int b);
int lorai_seen_twice(lora_codec_t *v, int ctx, int other, int b);
int lorai_raw(lora_codec_t *v, int b);
int lorai_golomb(lora_codec_t *v, int x);
void lorai_start(coder_t *s, int dec, uint8_t *buf, int size);
int lorai_finish(coder_t *s);

/* transform.c */
void lorai_forward(const kernel_t *k, const float *x, float *y);
void lorai_inverse(const kernel_t *k, const float *y, float *x);
void lorai_set_kernel(kernel_t *k, int n);

/* quantize.c */
int lorai_code_large(lora_codec_t *v, int base, int m);
float lorai_quantize(const lora_codec_t *v, const kernel_t *t, const float *y, float all, int class, int near,
                     int16_t *out);
void lorai_rebuild(const lora_codec_t *v, const kernel_t *k, const int16_t *b, float *d);
void lorai_set_step(lora_codec_t *v, int index);

/* predict.c */
void lorai_intra(const lora_codec_t *v, const uint8_t *q, int n, int left, int top, int mode, int16_t *p);
void lorai_motion(const lora_codec_t *v, const uint8_t *q, int n, int x, int y, int mx, int my, int taps,
                  uint8_t *p);
void lorai_neighbours(const lora_codec_t *v, const block_t *self, int m, int part, const int16_t **a,
                      const int16_t **b, const int16_t **c);
void lorai_guess_motion(const lora_codec_t *v, const block_t *self, int m, int part, int *px, int *py);
int lorai_candidates(const lora_codec_t *v, int m, int16_t to[4][2]);

/* syntax.c */
float lorai_difference_cost(const lora_codec_t *v, int axis, int d);
float lorai_vector_cost(const lora_codec_t *v, int dx, int dy);
float lorai_merge_cost(const lora_codec_t *v, int i, int n);
float lorai_size_cost(const lora_codec_t *v, int inter, int size);
void lorai_code_block(lora_codec_t *v, int m, int inter_frame);
float lorai_mode_cost(const lora_codec_t *v, int left, int top, int mode);

/* reconstruct.c */
void lorai_predict(const lora_codec_t *v, const block_t *b, int m, uint8_t *p);
void lorai_add(uint8_t *q, int w, int n, const float *d);
void lorai_draw(lora_codec_t *v, int m, const uint8_t *made);

/* loop_filter.c */
void lorai_filters(lora_codec_t *v, const uint8_t *px);

/* search.c */
float lorai_contrast(const uint8_t *s, int w);
float lorai_square_error(const uint8_t *a, int w, const uint8_t *p);
float lorai_search(const lora_codec_t *v, const block_t *self, const uint8_t *s, const uint8_t *ref, int m,
                   int part, int px, int py, int16_t *to);

/* encoder.c */
void lorai_encode_block(lora_codec_t *v, const uint8_t *px, int m, int inter_frame);

/* codec.c */
int lorai_kind_of(const lora_codec_t *v, int inter_frame, int count);
void lorai_accept(lora_codec_t *v, int inter_frame);
void lorai_describe(const lora_codec_t *v, lora_info_t *info, int inter_frame, float psnr);
float lorai_factor(const lora_codec_t *v, int kind);
int lorai_code_frame(lora_codec_t *v, const uint8_t *px, int inter_frame, float step, uint8_t *out,
                     int capacity, float *psnr);

/* ========== Small functions of the inner loops ========== */

static inline float cost(const lora_codec_t *v, int ctx, int b) { return v->price[ctx][b]; }
static inline float golomb_cost(int x)
{
    int n = 0;
    while ((x + 1) >> (n + 1)) n++;
    return (float)(2 * n + 1);
}

/* What a level of k > 0 is worth. */
static inline float value(const lora_codec_t *v, int k)
{
    return ((float)k - (k == 1 ? v->bias : 0.5f * v->bias)) * v->step;
}

static inline uint8_t clamp8(float x) { return x <= 0 ? 0 : x >= 255 ? 255 : (uint8_t)(x + 0.5f); }
static inline int limit(int x, int hi) { return x < 0 ? 0 : x > hi ? hi : x; }
static inline int around(const lora_codec_t *v, int x4, int y4)
{
    int w = v->w / 4;
    return (x4 > 0 && v->nz[y4 * w + x4 - 1]) + (y4 > 0 && v->nz[(y4 - 1) * w + x4]);
}

static inline void mark(lora_codec_t *v, int x4, int y4, int n4, int on)
{
    for (int r = 0; r < n4; r++) memset(v->nz + (y4 + r) * (v->w / 4) + x4, on, (size_t)n4);
}

static inline int unit_of(const lora_codec_t *v) { return v->c.tool[LORA_QUARTER] ? 1 : 2; }
static inline int skips_around(const lora_codec_t *v, int m)
{
    return (m % v->mw && v->mb[m - 1].skip) + (m >= v->mw && v->mb[m - v->mw].skip);
}

static inline int coded_around(const lora_codec_t *v, int m)
{
    return (m % v->mw && v->mb[m - 1].coded) + (m >= v->mw && v->mb[m - v->mw].coded);
}

static inline int busy(const block_t *b) { return b->intra || b->coded; }
/* Which of the three sets of probabilities: by the levels above and at the left, or by the two before. */
static inline int around_level(const kernel_t *t, const int16_t *b, int i)
{
    int l = abs(b[t->left[i]]), u = abs(b[t->top[i]]);
    return (l > 2 ? 2 : l) + (u > 2 ? 2 : u);
}

static inline int allowed(int mode, int left, int top)
{
    return mode == P_DC || (mode == P_LEFT && left) || (mode == P_TOP && top) || (left && top);
}

#endif /* LIMG_LORA_INTERNAL_H */
