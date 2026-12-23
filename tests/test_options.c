/**
 * @file test_options.c
 * @brief Quality scale, custom tables and the options that remove parts.
 *
 * The first rule under test is that a zeroed option changes nothing.
 */

#include "libimage.h"
#include "internal.h"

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

enum { W = 61, H = 43 };
static uint8_t g_pixels[W * H * 3];
static const limg_image_t IMAGE = {.width = W, .height = H, .data = g_pixels};

/* Smooth areas, an edge and some noise. */
static void make_image(void)
{
    uint32_t seed = 88172645u;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int c = 0; c < 3; c++) {
        seed = seed * 1664525u + 1013904223u;
        int v = 40 + x * 2 + y * (c + 1) + (int)(seed >> 28) + (x > 30 ? 60 : 0) - (c == 1) * y;
        g_pixels[(y * W + x) * 3 + c] = (uint8_t)(v > 255 ? 255 : v);
    }
}

typedef struct { uint8_t *data; size_t length; } file_t;

static file_t encode(const limg_image_t *image, limg_params_t params)
{
    file_t f = {0};
    size_t capacity = limg_jfif_max_size(image->width, image->height, image->format, &params);
    f.data = malloc(capacity ? capacity : 1);
    if (!f.data) abort();
    if (limg_jfif_encode_buffer(image, &params, f.data, capacity, &f.length) != LIMG_SUCCESS) f.length = 0;
    return f;
}

static int same_file(limg_params_t a, limg_params_t b)
{
    file_t x = encode(&IMAGE, a), y = encode(&IMAGE, b);
    int same = x.length > 0 && x.length == y.length && memcmp(x.data, y.data, x.length) == 0;
    free(x.data);
    free(y.data);
    return same;
}

/* ========== Quality ========== */

static void test_quality(void)
{
    int close = 1, monotonic = 1;
    size_t previous = 0;
    for (int q = 2; q <= 100; q++) {
        int32_t steps[2][64], percent = q < 50 ? 5000 / q : 200 - 2 * q;
        limgi_plain_steps(NULL, limg_quality_to_factor(q), steps);
        for (int i = 0; i < 64; i++) for (int t = 0; t < 2; t++) {
            int32_t base = (t ? limgi_Q50_CHROMA : limgi_Q50_LUMA)[i];
            int32_t libjpeg = (base * percent + 50) / 100;
            if (libjpeg < 1) libjpeg = 1;
            /* Below 50, libjpeg also truncates the percentage. */
            if (abs(libjpeg - steps[t][i]) > 1 + base / 100) close = 0;
        }
        file_t f = encode(&IMAGE, (limg_params_t){.quality = q});
        /* A changed level can happen to have a shorter code: allow 1%. */
        if (f.length * 100 < previous * 99) monotonic = 0;
        previous = f.length;
        free(f.data);
    }
    CHECK(close, "steps follow the libjpeg quality scale");
    CHECK(monotonic, "the file grows with the quality");
    CHECK(limg_quality_to_factor(50) == 1.0f && limg_quality_to_factor(75) == 0.5f &&
          limg_quality_to_factor(0) == 0.0f && limg_quality_to_factor(101) == 0.0f, "reference qualities");
    CHECK(same_file((limg_params_t){.quality = 75}, (limg_params_t){.quality_factor = 0.5f}) &&
          same_file((limg_params_t){.quality = 75, .quality_factor = 9}, (limg_params_t){.quality = 75}),
          "quality 75 is k = 0.5 and overrides quality_factor");

    limg_compressed_t *comp = NULL;
    limg_params_t none = {0}, high = {.quality = 101}, low = {.quality = -1, .quality_factor = 1};
    CHECK(limg_compress(&IMAGE, &none, &comp) == LIMG_ERROR_INVALID_QUALITY &&
          limg_compress(&IMAGE, &high, &comp) == LIMG_ERROR_INVALID_QUALITY &&
          limg_compress(&IMAGE, &low, &comp) == LIMG_ERROR_INVALID_QUALITY, "a missing or invalid quality is refused");
}

/* ========== Tables ========== */

static void test_tables(void)
{
    limg_quant_tables_t standard, flat;
    limg_compressed_t *comp = NULL;
    limg_image_t *image = NULL;
    int steps = 1, inverse = 1;

    limg_standard_tables(&standard);
    CHECK(same_file((limg_params_t){.quality = 60}, (limg_params_t){.quality = 60, .tables = &standard}),
          "passing the standard tables changes nothing");

    memset(flat.luma, 10, 64);
    memset(flat.chroma, 20, 64);
    file_t f = encode(&IMAGE, (limg_params_t){.quality_factor = 1, .tables = &flat});
    for (int i = 0; i < 64; i++) steps &= f.data[25 + i] == 10 && f.data[25 + 69 + i] == 20;
    CHECK(steps, "the .jpg declares the custom tables");
    free(f.data);

    for (int m = 0; m < LIMG_DCT_IDENTITY; m++) {
        limg_params_t params = {.quality_factor = 1, .dct_method = (limg_dct_method_t)m, .tables = &flat};
        if (limg_compress(&IMAGE, &params, &comp) != LIMG_SUCCESS) abort();
        inverse &= comp->has_tables && limg_decompress(comp, &image) == LIMG_SUCCESS;
        double error = 0;
        for (int i = 0; image && i < W * H * 3; i++) error += pow(image->data[i] - g_pixels[i], 2);
        inverse &= error / (W * H * 3) < 40;
        limg_free_image(image);
        limg_free_compressed(comp);
        image = NULL;
    }
    CHECK(inverse, "decoding uses the custom tables");

    flat.chroma[63] = 0;
    limg_params_t params = {.quality = 50, .tables = &flat};
    file_t none = encode(&IMAGE, params);
    CHECK(limg_compress(&IMAGE, &params, &comp) == LIMG_ERROR_INVALID_QUALITY && none.length == 0,
          "a zero step is refused");
    free(none.data);
}

int main(void)
{
    printf("libimage option tests %s\n", limg_version());
    make_image();
    test_quality();
    test_tables();
    printf(g_failures ? "%d option test(s) failed.\n" : "All option tests passed.\n", g_failures);
    return g_failures != 0;
}
