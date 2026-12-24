/**
 * @file test_lora.c
 * @brief LoRa video: the codec, the link over a channel that loses packets, and the camera frames.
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
    uint8_t *px = malloc(W * H), out[LORA_FRAME_MAX];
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

/* ========== Link ========== */

/* Sends "count" frames through a channel that loses "loss" percent of the packets of each direction. */
static int transfer(int count, int loss, int *again)
{
    static uint8_t frames[400][LORA_FRAME_MAX], got[LORA_FRAME_MAX];
    static int sizes[400];
    lora_sender_t *sender = lora_sender_new();
    lora_receiver_t *receiver = lora_receiver_new();
    lora_sender_stats_t stats;
    int written = 0, arrived = 0, right = 1, finished = 0;
    uint32_t clock = 0xFFFFFF00u;       /* it wraps on the way */
    if (!sender || !receiver) abort();
    for (int i = 0; i < count; i++) {
        sizes[i] = 1 + (int)(next_random() % (i % 10 ? 700 : LORA_FRAME_MAX));
        for (int j = 0; j < sizes[i]; j++) frames[i][j] = (uint8_t)next_random();
    }
    for (long turn = 0; turn < 400000 && right; turn++, clock++) {
        uint8_t packet[LORA_PACKET_MAX], reply[LORA_REPLY_SIZE];
        int size, answer = 0, n;
        if (written < count && turn % 3 == 0) written += lora_sender_write(sender, frames[written], sizes[written]) == 1;
        else if (written == count && !finished) { lora_sender_finish(sender); finished = 1; }
        lora_action_t action = lora_sender_next(sender, clock, packet, &size);
        if (action == LORA_BROKEN) right = 0;
        if (action == LORA_DONE) break;
        if (action == LORA_SEND || action == LORA_ASK) {
            right &= size >= 2 && size <= LORA_PACKET_MAX;
            for (int copy = next_random() % 50 == 0 ? 2 : 1; copy > 0; copy--)      /* now and then, twice */
                if ((int)(next_random() % 100) >= loss) answer = lora_receiver_packet(receiver, packet, size, reply);
            if (action == LORA_ASK && !(answer && (int)(next_random() % 100) >= loss && lora_sender_heard(sender, reply, answer)))
                lora_sender_silence(sender);
        }
        /* a slow reader fills the receiver, which then takes no more */
        while ((!loss || next_random() % 4 == 0) && (n = lora_receiver_frame(receiver, got, sizeof(got))) != 0) {
            right &= arrived < count && n == sizes[arrived] && !memcmp(got, frames[arrived], (size_t)n);
            arrived++;
        }
    }
    for (int n; right && (n = lora_receiver_frame(receiver, got, sizeof(got))) != 0; arrived++)
        right &= arrived < count && n == sizes[arrived] && !memcmp(got, frames[arrived], (size_t)n);
    uint8_t packet[LORA_PACKET_MAX];
    int size;
    right &= lora_sender_next(sender, clock, packet, &size) == LORA_DONE && lora_sender_queued(sender) == 0;
    lora_sender_stats(sender, &stats);
    *again = (int)stats.again;
    lora_sender_free(sender);
    lora_receiver_free(receiver);
    return right && arrived == count;
}

static void test_link(void)
{
    static const int losses[] = {0, 5, 20, 50};
    uint8_t packet[LORA_PACKET_MAX], reply[LORA_REPLY_SIZE], big[LORA_FRAME_MAX + 1] = {0};
    int size, again;
    g_seed = 99;
    for (int i = 0; i < 4; i++) {
        int right = transfer(400, losses[i], &again);
        CHECK(right && (losses[i] || !again), "400 frames arrive in order with %d%% of losses (%d packets sent again)", losses[i], again);
    }

    lora_sender_t *s = lora_sender_new();
    lora_receiver_t *r = lora_receiver_new();
    if (!s || !r) abort();
    CHECK(lora_sender_write(s, big, 0) == -1 && lora_sender_write(s, big, sizeof(big)) == -1, "frames that are empty or too large are refused");
    int early = 0, wrote = lora_sender_write(s, big, 20);
    for (uint32_t t = 5000; t <= 5040; t++) early |= lora_sender_next(s, t, packet, &size) != LORA_IDLE;
    CHECK(wrote == 1 && !early && lora_sender_next(s, 5041, packet, &size) == LORA_SEND && size == 23, "a packet that is not full leaves after 40 ms");
    CHECK(lora_sender_heard(s, reply, sizeof(reply)) == 0, "an answer without a question is ignored");
    lora_sender_finish(s);
    CHECK(lora_sender_next(s, 5042, packet, &size) == LORA_ASK && size == 2, "the end asks if everything arrived");
    static const uint8_t strange[LORA_REPLY_SIZE] = {0x60, 7, 0, 0, 0}, other[LORA_REPLY_SIZE] = {0x61, 1, 0, 0, 0};
    CHECK(!lora_sender_heard(s, strange, 5) && !lora_sender_heard(s, other, 5) && !lora_sender_heard(s, strange, 4), "packets of others are ignored");
    int turns = 0;
    for (lora_sender_silence(s); lora_sender_next(s, 6000, packet, &size) == LORA_ASK; turns++) lora_sender_silence(s);
    CHECK(turns == 59 && lora_sender_next(s, 6000, packet, &size) == LORA_BROKEN, "it gives up after 60 questions without answer");
    lora_sender_free(s);

    s = lora_sender_new();
    if (!s) abort();
    int count = 0;
    while (lora_sender_write(s, big, LORA_FRAME_MAX) == 1) count++;
    CHECK(count == 3 && lora_sender_queued(s) == 3 * (LORA_FRAME_MAX + 2), "a full queue refuses a frame");
    lora_sender_free(s);

    static const uint8_t foreign[] = {0xF0, 1, 2, 3}, damaged[] = {0x51, 0, 0xFF, 0xFF, 1};
    CHECK(!lora_receiver_packet(r, foreign, 4, reply) && !lora_receiver_packet(r, damaged, 1, reply) && !lora_receiver_frame(r, big, sizeof(big)),
          "the receiver ignores what is not of this link");
    CHECK(lora_receiver_packet(r, damaged, 5, reply) == LORA_REPLY_SIZE && reply[1] == 1 && lora_receiver_frame(r, big, sizeof(big)) == -1,
          "a sequence that makes no sense is reported");
    lora_receiver_free(r);
}

/* ========== Camera frames ========== */

static int g_bits;
static void put_bits(uint8_t *out, int value, int n)
{
    for (int i = n - 1; i >= 0; i--, g_bits++)
        if (value >> i & 1) out[g_bits / 8] |= (uint8_t)(0x80 >> g_bits % 8);
}

static int feed_encode(const uint8_t *px, int w, int h, int error, int k, uint8_t *out)
{
    int step = 2 * error + 1;
#define AT(x, y) ((px[(y) * w + (x)] + error) / step)
    out[0] = (uint8_t)error;
    g_bits = 8;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int left = x ? AT(x - 1, y) : y ? AT(0, y - 1) : 0, up = y ? AT(x, y - 1) : left, corner = x && y ? AT(x - 1, y - 1) : up;
        int low = left < up ? left : up, high = left < up ? up : left;
        int d = AT(x, y) - (corner >= high ? low : corner <= low ? high : left + up - corner), z = d < 0 ? -2 * d - 1 : 2 * d;
        if (x % 16 == 0) put_bits(out, k, 3);
        for (int i = z >> k; i > 0; i--) put_bits(out, 0, 1);
        put_bits(out, 1, 1);
        put_bits(out, z & ((1 << k) - 1), k);
    }
#undef AT
    return (g_bits + 7) / 8;
}

static void test_feed(void)
{
    static uint8_t px[64 * 48], back[64 * 48], out[64 * 48 * 70];
    int right = 0, total = 0, cut = 0;
    for (int error = 0; error < 64; error = error * 2 + 1) for (int k = 0; k < 8; k++, total++) {
        int worst = 0;
        for (int i = 0; i < 64 * 48; i++) px[i] = (uint8_t)(total % 3 ? next_random() : (uint32_t)(i % 64 * 4));
        memset(out, 0, sizeof(out));
        int n = feed_encode(px, 64, 48, error, k, out);
        uint8_t *exact = malloc((size_t)n);
        if (!exact) abort();
        memcpy(exact, out, (size_t)n);
        if (lora_feed_decode(exact, n, back, 64, 48)) worst = 999;
        for (int i = 0; i < 64 * 48; i++) worst = abs(px[i] - back[i]) > worst ? abs(px[i] - back[i]) : worst;
        right += worst <= error;
        cut += lora_feed_decode(exact, n / 2, back, 64, 48) == -1;
        free(exact);
    }
    CHECK(right == total, "camera frames keep the error that they promise (%d of %d)", right, total);
    CHECK(cut == total, "and are refused if they were cut short");
}

int main(void)
{
    make_world();
    test_codec();
    test_options();
    test_link();
    test_feed();
    printf(g_failures ? "\n%d checks failed\n" : "\nAll checks passed\n", g_failures);
    return g_failures != 0;
}
