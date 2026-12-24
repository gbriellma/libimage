/**
 * @file test_jfif.c
 * @brief Structure, streaming and error handling of the .jpg encoder.
 *
 * test_libjpeg.c checks the content with an independent decoder.
 */

#include "libimage.h"
#include "core/internal.h"

#include <stdio.h>

static int g_failures = 0;

#define CHECK(cond, ...)                         \
    do {                                         \
        int ok_ = (cond);                        \
        printf("%s ", ok_ ? "[ok]" : "[FAIL]");  \
        printf(__VA_ARGS__);                     \
        printf("\n");                            \
        if (!ok_) g_failures++;                  \
    } while (0)

static uint32_t g_seed = 2463534242u;
static uint32_t next_random(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* Ramps with noise: exercises long zero runs and large levels alike. */
static uint8_t *make_pixels(int32_t w, int32_t h, int channels)
{
    uint8_t *p = malloc((size_t)w * h * channels);
    if (!p) abort();
    for (int32_t y = 0; y < h; y++)
        for (int32_t x = 0; x < w; x++)
            for (int c = 0; c < channels; c++)
                p[((size_t)y * w + x) * channels + c] =
                    (uint8_t)(x * 3 + y * (c + 1) + (x > w / 2 ? next_random() % 64 : 0));
    return p;
}

typedef struct {
    uint8_t *data;
    size_t length, capacity;
    int calls_left;             /* -1: never fails */
} sink_t;

static int sink_write(void *context, const uint8_t *data, size_t length)
{
    sink_t *s = context;
    if (s->calls_left == 0) return -1;
    if (s->calls_left > 0) s->calls_left--;
    if (s->length + length > s->capacity) return -1;
    memcpy(s->data + s->length, data, length);
    s->length += length;
    return 0;
}

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

/* Walks the marker segments up to SOS, then checks the entropy-coded bytes. */
static int valid_structure(const uint8_t *d, size_t n, uint32_t w, uint32_t h, int components)
{
    size_t i = 2;
    int dqt = 0, dht = 0, sof = 0;
    if (n < 4 || u16(d) != 0xFFD8 || u16(d + n - 2) != 0xFFD9) return 0;
    if (u16(d + 2) != 0xFFE0 || memcmp(d + 6, "JFIF", 5) != 0) return 0;
    for (;;) {
        uint32_t marker = u16(d + i), length = u16(d + i + 2);
        const uint8_t *body = d + i + 4;
        if (marker == 0xFFDB) dqt++;
        if (marker == 0xFFC4) dht++;
        if (marker == 0xFFC0)
            sof = body[0] == 8 && u16(body + 1) == h && u16(body + 3) == w && body[5] == components;
        i += 2 + length;
        if (i + 2 >= n) return 0;
        if (marker == 0xFFDA) break;
    }
    for (; i < n - 2; i++)
        if (d[i] == 0xFF && d[++i] != 0x00) return 0;
    return sof && dqt == (components == 1 ? 1 : 2) && dht == 2 * dqt;
}

static void test_streaming(void)
{
    static const int32_t SIZES[][2] = {{1, 1}, {8, 8}, {17, 9}, {33, 47}, {64, 48}};
    int structure = 1, chunks = 1, strides = 1, measured = 1, total = 0;

    for (int m = 0; m < LIMG_DCT_IDENTITY; m++)
    for (int ss = 0; ss < 3; ss++)
    for (int gray = 0; gray < 2; gray++)
    for (size_t z = 0; z < sizeof(SIZES) / sizeof(SIZES[0]); z++) {
        int32_t w = SIZES[z][0], h = SIZES[z][1];
        int channels = gray ? 1 : 3;
        size_t row = (size_t)w * channels, padded = row + 5, capacity = 65536, length = 0, needed = 0;
        uint8_t *pixels = make_pixels(w, h, channels);
        uint8_t *loose = malloc(padded * h), *a = malloc(capacity), *b = malloc(capacity);
        limg_image_t image = {.width = w, .height = h, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888, .data = pixels};
        limg_params_t params = {.quality_factor = 0.3f, .dct_method = (limg_dct_method_t)m, .subsampling = (limg_subsampling_t)ss};
        if (!loose || !a || !b) abort();
        for (int32_t y = 0; y < h; y++) memcpy(loose + padded * y, pixels + row * y, row);

        total++;
        structure &= limg_jfif_encode_buffer(&image, &params, a, capacity, &length) == LIMG_SUCCESS &&
                     valid_structure(a, length, (uint32_t)w, (uint32_t)h, channels);
        measured &= limg_jfif_encode_buffer(&image, &params, NULL, 0, &needed) ==
                        LIMG_ERROR_BUFFER_TOO_SMALL && needed == length;
        measured &= limg_jfif_encode_buffer(&image, &params, b, length, &needed) == LIMG_SUCCESS;
        measured &= limg_jfif_encode_buffer(&image, &params, b, length - 1, &needed) ==
                        LIMG_ERROR_BUFFER_TOO_SMALL && needed == length;

        for (int with_stride = 0; with_stride < 2; with_stride++) {
            sink_t sink = {b, 0, capacity, -1};
            limg_stream_t *s = NULL;
            int ok = limg_stream_open(w, h, image.format, &params, sink_write, &sink, &s) == LIMG_SUCCESS;
            for (int32_t y = 0; ok && y < h;) {
                int32_t count = 1 + (int32_t)(next_random() % 20);
                if (count > h - y) count = h - y;
                ok = limg_stream_write_rows(s, with_stride ? loose + padded * y : pixels + row * y,
                                            with_stride ? padded : 0, count) == LIMG_SUCCESS;
                y += count;
            }
            ok &= limg_stream_close(s) == LIMG_SUCCESS;
            ok &= sink.length == length && memcmp(a, b, length) == 0;
            if (with_stride) strides &= ok; else chunks &= ok;
        }
        free(pixels); free(loose); free(a); free(b);
    }
    CHECK(structure, "marker structure and byte stuffing in %d files", total);
    CHECK(measured, "buffer output reports the size it needs");
    CHECK(chunks, "rows in random pieces give the same file");
    CHECK(strides, "padded rows give the same file");
}

/* Alternating extremes at q = 1 give the longest codes the encoder can reach. */
static void test_max_size(void)
{
    int ok = 1;
    size_t closest = 0;
    for (int m = 0; m < LIMG_DCT_IDENTITY; m++)
    for (int ss = 0; ss < 3; ss++) for (int gray = 0; gray < 2; gray++) for (int kind = 0; kind < 3; kind++) {
        int32_t w = 1 + (int32_t)(next_random() % 40), h = 1 + (int32_t)(next_random() % 40);
        limg_image_t image = {.width = w, .height = h, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888,
                              .data = make_pixels(w, h, 3)};
        limg_params_t params = {.quality_factor = 0.01f, .dct_method = (limg_dct_method_t)m,
                                .subsampling = (limg_subsampling_t)ss};
        size_t length = 0, limit = limg_jfif_max_size(w, h, image.format, &params);
        for (int32_t i = 0; i < w * h * 3; i++)
            image.data[i] = kind == 0 ? (uint8_t)next_random() : (next_random() & 1) ? 255 : 0;
        if (kind == 2) memset(image.data, 0, (size_t)w * h * 3);
        limg_compressed_t *comp = NULL;
        limg_jfif_encode_buffer(&image, &params, NULL, 0, &length);
        ok &= length > 0 && length <= limit;
        if (length * 100 / limit > closest) closest = length * 100 / limit;

        params.flags = LIMG_FLAG_SKIP_QUANTIZATION;
        if (limg_compress(&image, &params, &comp) != LIMG_SUCCESS) abort();
        limit = limg_frame_max_size(comp);
        uint8_t *frame = malloc(limit);
        if (!frame) abort();
        ok &= limg_frame_encode(comp, 0, frame, limit, &length) == LIMG_SUCCESS;
        free(frame); free(image.data);
        limg_free_compressed(comp);
    }
    CHECK(ok, "no file or frame exceeds the announced maximum (closest .jpg: %zu%%)", closest);
    limg_params_t params = {.quality_factor = 1};
    CHECK(limg_jfif_max_size(0, 8, LIMG_FORMAT_RGB888, &params) == 0 &&
          limg_jfif_max_size(8, 65536, LIMG_FORMAT_RGB888, &params) == 0 &&
          limg_jfif_max_size(8, 8, LIMG_FORMAT_RGB888, NULL) == 0 && limg_frame_max_size(NULL) == 0,
          "invalid images have no maximum");
}

static void test_errors(void)
{
    uint8_t *pixels = make_pixels(64, 64, 3), *out = malloc(65536);
    limg_image_t image = {.width = 64, .height = 64, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality_factor = 0.1f, .dct_method = LIMG_DCT_LOEFFLER, .subsampling = LIMG_SUBSAMP_420}, bad;
    sink_t sink = {out, 0, 65536, -1};
    limg_stream_t *s = NULL;
    size_t length;
    int all = 1, writes;

    if (!out) abort();
    for (int32_t i = 0; i < 4; i++) {
        static const int32_t BAD[4][2] = {{0, 8}, {8, -1}, {65536, 8}, {8, 65536}};
        all &= limg_stream_open(BAD[i][0], BAD[i][1], LIMG_FORMAT_RGB888, &params, sink_write,
                                &sink, &s) == LIMG_ERROR_INVALID_DIMENSIONS && s == NULL;
    }
    CHECK(all, "rejects dimensions that a .jpg cannot store");
    bad = params; bad.dct_method = LIMG_DCT_IDENTITY;
    CHECK(limg_jfif_encode(&image, &bad, sink_write, &sink) == LIMG_ERROR_INVALID_METHOD,
          "rejects the identity transform");
    bad = params; bad.quality_factor = 0.0f;
    CHECK(limg_jfif_encode(&image, &bad, sink_write, &sink) == LIMG_ERROR_INVALID_QUALITY,
          "rejects an invalid quality factor");
    CHECK(limg_jfif_encode(&image, &params, NULL, NULL) == LIMG_ERROR_NULL_POINTER &&
          limg_jfif_encode_buffer(&image, &params, NULL, 1, &length) == LIMG_ERROR_NULL_POINTER,
          "rejects null outputs");

    CHECK(limg_stream_open(64, 64, LIMG_FORMAT_RGB888, &params, sink_write, &sink, &s) == LIMG_SUCCESS &&
          limg_stream_write_rows(s, pixels, 0, 65) == LIMG_ERROR_INVALID_DIMENSIONS &&
          limg_stream_write_rows(s, pixels, 191, 1) == LIMG_ERROR_INVALID_DIMENSIONS &&
          limg_stream_write_rows(s, pixels, 0, 63) == LIMG_SUCCESS &&
          limg_stream_close(s) == LIMG_ERROR_INCOMPLETE_IMAGE,
          "reports extra rows, a short stride and missing rows");

    /* Fail at every possible write in turn. */
    sink.length = 0;
    all = limg_jfif_encode(&image, &params, sink_write, &sink) == LIMG_SUCCESS;
    writes = (int)((sink.length + 511) / 512);
    for (int i = 0; i < writes; i++) {
        sink_t failing = {out, 0, 65536, i};
        all &= limg_jfif_encode(&image, &params, sink_write, &failing) == LIMG_ERROR_WRITE_FAILED;
    }
    CHECK(all && writes > 3, "reports a failure in any of %d writes", writes);
    free(pixels); free(out);
}

static void test_quantization(void)
{
    static const int STEPS[] = {1, 2, 3, 6, 7, 16, 99, 121, 254, 255};
    int32_t table[64], block[64], expected[64], got[64];
    uint32_t reciprocals[64];
    int same = 1, exact = 1;

    for (size_t q = 0; q < sizeof(STEPS) / sizeof(STEPS[0]); q++) {
        for (int i = 0; i < 64; i++) table[i] = STEPS[q];
        for (int m = 0; m < LIMG_DCT_IDENTITY; m++) {
            static const double NORM2[5][8] = {
                {1, 1, 1, 1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1, 1, 1},
                {8, 6, 4, 6, 8, 6, 4, 6}, {8, 4, 4, 4, 8, 4, 4, 4},
                {32, 18, 16, 18, 32, 18, 16, 18}
            };
            limgi_quant_reciprocals(table, (limg_dct_method_t)m, reciprocals);
            for (int32_t v = -32768; v <= 32768; v += 64) {
                for (int i = 0; i < 64; i++) block[i] = v + i;
                limgi_quantize_reciprocal(block, reciprocals, 64, got);
                if (m <= LIMG_DCT_MATRIX) {
                    limgi_quantize(block, table, 64, expected);
                    same &= memcmp(expected, got, sizeof(got)) == 0;
                }
                for (int i = 0; i < 64; i++) {
                    double level = block[i] / (STEPS[q] * sqrt(NORM2[m][i / 8] * NORM2[m][i % 8]));
                    exact &= fabs(got[i] - level) <= 0.5 + fabs(level) * 4e-4;
                }
            }
        }
    }
    CHECK(same, "reciprocal quantization equals division for integer steps");
    CHECK(exact, "approximate transforms limgi_quantize by the step in the file");
}

int main(void)
{
    printf("libimage .jpg encoder tests %s\n", limg_version());
    test_streaming();
    test_max_size();
    test_errors();
    test_quantization();
    printf(g_failures ? "%d .jpg test(s) failed.\n" : "All .jpg tests passed.\n", g_failures);
    return g_failures != 0;
}
