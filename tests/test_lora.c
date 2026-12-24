/**
 * @file test_lora.c
 * @brief LoRa video: the codec.
 */

#include "libimage/lora.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, ...)                         \
    do {                                         \
        int ok_ = (cond);                        \
        printf("%s ", ok_ ? "[ok]" : "[FAIL]");  \
        printf(__VA_ARGS__);                     \
        printf("\n");                            \
        if (!ok_) g_failures++;                  \
    } while (0)

static uint32_t g_seed = 1;
static uint32_t next_random(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* ========== Codec ========== */

enum { W = 128, H = 128, FRAMES = 48, BIG = 256 };
static uint8_t g_world[BIG][BIG];

/* Smooth texture, only with integers: every computer gets the same frames. */
static void make_world(void)
{
    static int a[BIG][BIG], b[BIG][BIG];
    g_seed = 7;
    for (int y = 0; y < BIG; y++) for (int x = 0; x < BIG; x++) a[y][x] = (int)(next_random() % 4096);
    for (int turn = 0; turn < 3; turn++) {
        for (int y = 0; y < BIG; y++) for (int x = 0; x < BIG; x++) {
            int sum = 0;
            for (int i = -2; i <= 2; i++) for (int j = -2; j <= 2; j++) sum += a[(y + i) & (BIG - 1)][(x + j) & (BIG - 1)];
            b[y][x] = sum / 25;
        }
        memcpy(a, b, sizeof(a));
    }
    for (int y = 0; y < BIG; y++) for (int x = 0; x < BIG; x++) {
        int v = 128 + (a[y][x] - 2048) / 2;
        g_world[y][x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

/* The camera moves half a pixel per frame, a bright square crosses the scene, and there is noise. */
static void scene(int k, uint8_t *px, int w, int h)
{
    g_seed = 1000u + (uint32_t)k;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int u = x + k / 2, v = g_world[y + 8][u];
        if (k & 1) v = (v + g_world[y + 8][u + 1] + 1) / 2;
        if (y >= h / 4 && y < h / 2 && x >= w / 4 + k && x < w / 2 + k) v += 50;
        v += (int)(next_random() % 5) - 2;
        px[y * w + x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

static uint32_t digest(uint32_t hash, const uint8_t *p, int n)
{
    while (n--) hash = (hash ^ *p++) * 16777619u;
    return hash;
}

static void (*g_job)(void *);
static void *g_job_data;
static void start_job(void (*job)(void *), void *data) { g_job = job; g_job_data = data; }
static void wait_job(void) { g_job(g_job_data); }

static void test_codec(void)
{
    uint8_t *px = malloc(W * H), out[4096];
    lora_codec_t *encoder = lora_open(NULL, W, H), *decoder = lora_open(NULL, W, H), *other = lora_open(NULL, W, H);
    lora_rate_t rate;
    lora_info_t info;
    int same = 0, bytes = 0, sizes[FRAMES], good = 0;
    uint32_t stream = 2166136261u, picture = 2166136261u;
    if (!px || !encoder || !decoder || !other) abort();

    lora_rate_start(&rate, 650, 650, 26);
    for (int k = 0; k < FRAMES; k++) {
        scene(k, px, W, H);
        int n = lora_encode_rate(encoder, &rate, px, 0, 650, out, sizeof(out), &info);
        sizes[k] = n;
        if (n < 0) break;
        bytes += k ? n : 0;
        good += info.psnr >= 26;
        stream = digest(stream, out, n);
        uint8_t *exact = malloc((size_t)n);     /* so that ASan sees a read past the end */
        if (!exact) abort();
        memcpy(exact, out, (size_t)n);
        same += lora_decode(decoder, exact, n, &info) == n && !memcmp(lora_picture(decoder), lora_picture(encoder), W * H);
        picture = digest(picture, lora_picture(decoder), W * H);
        free(exact);
    }
    CHECK(same == FRAMES, "%d of %d frames decode to the picture of the encoder", same, FRAMES);
    CHECK(good == FRAMES, "%d of %d frames have at least 26 dB", good, FRAMES);
    CHECK(bytes / (FRAMES - 1) > 450 && bytes / (FRAMES - 1) < 800, "%d bytes per frame for a budget of 650", bytes / (FRAMES - 1));
    /* Boards and computers must agree: these come from the first version of the codec. */
    CHECK(stream == 0xbacbaeedu, "the bytes are the ones of every machine (%08x)", (unsigned)stream);
    CHECK(picture == 0x9efec8fbu, "and so are the pictures (%08x)", (unsigned)picture);

    lora_close(encoder);
    encoder = lora_open(NULL, W, H);
    lora_set_helper(start_job, wait_job);
    lora_rate_start(&rate, 650, 650, 26);
    uint32_t again = 2166136261u;
    for (int k = 0; k < FRAMES; k++) {
        uint8_t noise[600];
        scene(k, px, W, H);
        int n = lora_encode_rate(encoder, &rate, px, 0, 650, out, sizeof(out), NULL);
        if (n != sizes[k]) break;
        again = digest(again, out, n);
        scene(k * 3, px, W, H);
        if (lora_encode(other, px, 0, 60, noise, sizeof(noise), NULL) < 0) lora_lost(other);
    }
    lora_set_helper(NULL, NULL);
    CHECK(again == stream, "a helper, or another codec at work, does not change the bytes");

    /* a frame that did not change */
    for (int k = 0; k < 4; k++) same = lora_encode(encoder, px, k == 0, 30, out, sizeof(out), NULL);
    CHECK(same > 0 && same < 12, "a frame that did not change takes %d bytes", same);

    /* losses */
    scene(1, px, W, H);
    int n = lora_encode(encoder, px, 0, 30, out, sizeof(out), &info);
    lora_lost(decoder);
    CHECK(!info.intra && lora_decode(decoder, out, n, NULL) == -1, "after a loss, only an intra frame is taken");
    n = lora_encode(encoder, px, 1, 30, out, sizeof(out), &info);
    CHECK(info.intra && lora_decode(decoder, out, n, NULL) == n && !memcmp(lora_picture(decoder), lora_picture(encoder), W * H),
          "an intra frame recovers the picture");
    CHECK(lora_encode(encoder, px, 1, 4, out, 100, NULL) == -1 && lora_encode(encoder, px, 0, 30, out, sizeof(out), &info) > 0 && info.intra,
          "a frame that does not fit is refused, and the next one is intra");
    free(px);
    lora_close(encoder);
    lora_close(decoder);
    lora_close(other);
}

static void test_options(void)
{
    static const int sizes[][2] = {{16, 16}, {352, 288}, {48, 352}};
    static uint8_t px[352 * 352], out[16384];
    lora_config_t config;
    int good = 0, refused = 0, total = 0;
    for (int i = 0; i < 3; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        lora_codec_t *encoder = lora_open(NULL, w, h), *decoder = lora_open(NULL, w, h);
        for (int k = 0; k < 3; k++, total++) {
            for (int j = 0; j < w * h; j++) px[j] = (uint8_t)((j % w * 3 + k * 2) ^ (j / w * 2));
            int n = lora_encode(encoder, px, 0, 60, out, sizeof(out), NULL);
            good += n > 0 && lora_decode(decoder, out, n, NULL) == n && !memcmp(lora_picture(decoder), lora_picture(encoder), (size_t)(w * h));
        }
        lora_close(encoder);
        lora_close(decoder);
    }
    CHECK(good == total, "%d of %d frames of other sizes are right", good, total);

    refused += !lora_open(NULL, 100, 128) + !lora_open(NULL, 0, 16) + !lora_open(NULL, 368, 16);
    for (int i = 0; i < LORA_COUNT; i++) {
        lora_default_config(&config);
        config.tool[i] = -1;
        refused += !lora_open(&config, 16, 16);
        config.tool[i] = 1000;
        refused += !lora_open(&config, 16, 16);
    }
    lora_default_config(&config);
    config.num[LORA_NUM_LAMBDA] = -1;
    refused += !lora_open(&config, 16, 16);
    CHECK(refused == 4 + 2 * LORA_COUNT, "invalid sizes and options are refused");
}

int main(void)
{
    make_world();
    test_codec();
    test_options();
    printf(g_failures ? "\n%d checks failed\n" : "\nAll checks passed\n", g_failures);
    return g_failures != 0;
}
