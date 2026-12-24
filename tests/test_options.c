/**
 * @file test_options.c
 * @brief Quality scale, custom tables and the options that remove parts.
 *
 * The first rule under test is that a zeroed option changes nothing.
 */

#include "libimage.h"
#include "core/internal.h"
#include "entropy/entropy.h"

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

/* ========== Fewer coefficients, no color ========== */

static void test_coefficients(void)
{
    int levels = 1, sizes = 1;
    size_t previous = 0;
    for (int m = 0; m <= LIMG_DCT_IDENTITY; m++) for (int n = 0; n <= 64; n += n < 4 ? 1 : 15) {
        limg_params_t params = {.quality = 80, .dct_method = (limg_dct_method_t)m};
        limg_compressed_t *all = NULL, *some = NULL;
        if (limg_compress(&IMAGE, &params, &all) != LIMG_SUCCESS) abort();
        params.coefficients = n;
        if (limg_compress(&IMAGE, &params, &some) != LIMG_SUCCESS) abort();
        for (int b = 0; b < all->num_blocks_y; b++) for (int i = 0; i < 64; i++) {
            int at = b * 64 + limgi_ZIGZAG_SCAN[i], keep = n == 0 || i < n;
            levels &= some->y_quantized[at] == (keep ? all->y_quantized[at] : 0) &&
                      some->cb_quantized[at] == (keep ? all->cb_quantized[at] : 0) &&
                      some->cr_quantized[at] == (keep ? all->cr_quantized[at] : 0);
        }
        limg_free_compressed(all);
        limg_free_compressed(some);
    }
    for (int n = 1; n <= 64; n++) {
        file_t f = encode(&IMAGE, (limg_params_t){.quality = 80, .coefficients = n});
        sizes &= f.length >= previous;
        previous = f.length;
        free(f.data);
    }
    CHECK(levels, "coefficients = n keeps the first n in zig-zag order");
    CHECK(sizes && same_file((limg_params_t){.quality = 80}, (limg_params_t){.quality = 80, .coefficients = 64}),
          "each coefficient kept adds to the file, up to all of them");

    limg_compressed_t *comp = NULL;
    limg_params_t params = {.quality = 80, .coefficients = 65};
    CHECK(limg_compress(&IMAGE, &params, &comp) == LIMG_ERROR_INVALID_QUALITY &&
          !same_file(params, params), "more than 64 coefficients are refused");
}

static void test_no_color(void)
{
    static uint8_t gray[W * H];
    limg_image_t image = {.width = W, .height = H, .format = LIMG_FORMAT_GRAY8, .data = gray};
    limg_params_t params = {.quality = 70, .subsampling = LIMG_SUBSAMP_400}, plain = {.quality = 70};
    limg_compressed_t *a = NULL, *b = NULL;
    limg_image_t *decoded = NULL;

    for (int i = 0; i < W * H; i++) {
        int32_t y, cb, cr;
        limgi_rgb_to_ycbcr(g_pixels[i * 3], g_pixels[i * 3 + 1], g_pixels[i * 3 + 2], &y, &cb, &cr);
        gray[i] = (uint8_t)(y + 128);
    }
    file_t from_rgb = encode(&IMAGE, params), from_gray = encode(&image, plain);
    CHECK(from_rgb.length > 0 && from_rgb.length == from_gray.length &&
          memcmp(from_rgb.data, from_gray.data, from_rgb.length) == 0, "4:0:0 writes the .jpg of the luma alone");
    free(from_rgb.data);
    free(from_gray.data);

    if (limg_compress(&IMAGE, &params, &a) != LIMG_SUCCESS || limg_compress(&image, &plain, &b) != LIMG_SUCCESS ||
        limg_decompress(a, &decoded) != LIMG_SUCCESS) abort();
    CHECK(a->num_blocks_chroma == 0 && !a->cb_quantized && decoded->format == LIMG_FORMAT_GRAY8 &&
          memcmp(a->y_quantized, b->y_quantized, (size_t)a->num_blocks_y * 256) == 0,
          "4:0:0 stores no chroma and decodes to grayscale");
    limg_free_image(decoded);
    limg_free_compressed(a);
    limg_free_compressed(b);
}

/* ========== Huffman tables ========== */

/* Codes must form a prefix code without the all-ones word (T.81 Annex C). */
static void test_optimal_tables(void)
{
    int valid = 1, best = 1;
    uint32_t seed = 7;
    for (int round = 0; round < 400; round++) {
        uint32_t frequency[257] = {0}, copy[257];
        limgi_huffman_spec_t spec;
        limgi_huffman_t codes;
        int used = 0, kraft = 0;
        double bits = 0, total = 0, entropy = 0;
        for (int i = 0; i < 256; i++) {
            seed = seed * 1664525u + 1013904223u;
            if (round % 4 == 0) frequency[i] = i < 45 ? (i < 2 ? 1 : frequency[i - 1] + frequency[i - 2]) : 0;
            else if (round % 4 == 1) frequency[i] = i == round % 256;
            else if (round % 4 == 2) frequency[i] = UINT32_MAX - (seed >> 20);
            else if (seed >> 30) frequency[i] = 1u << (seed >> 27);
            used += frequency[i] != 0;
            total += frequency[i];
        }
        memcpy(copy, frequency, sizeof(copy));
        limgi_optimal_huffman(&spec, frequency);
        limgi_build_codes(&codes, &spec);
        valid &= limgi_huffman_count(&spec) == used;
        for (int i = 0; i < 256; i++) {
            valid &= (codes.length[i] > 0) == (copy[i] > 0) && codes.length[i] <= 16;
            if (!copy[i]) continue;
            kraft += 65536 >> codes.length[i];
            valid &= codes.code[i] != (1u << codes.length[i]) - 1u;
            bits += (double)copy[i] * codes.length[i];
            entropy -= copy[i] * log2(copy[i] / total);
        }
        valid &= kraft < 65536;
        if (round % 4 == 3) best &= bits < entropy + 1.1 * total;
    }
    CHECK(valid, "optimal tables are valid, even for extreme frequencies");
    CHECK(best, "optimal codes stay near the entropy");
}

static int fail_after(void *context, const uint8_t *data, size_t length)
{
    int *left = context;
    (void)data; (void)length;
    return --*left < 0;
}

static void test_combinations(void)
{
    limg_params_t params = {.quality = 90, .flags = LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN};
    limg_stream_t *stream = NULL;
    size_t length;
    int calls = 1;
    CHECK(limg_jfif_encode(&IMAGE, &params, fail_after, &calls) == LIMG_ERROR_WRITE_FAILED,
          "an optimized file reports a failed write");
    CHECK(limg_stream_open(W, H, LIMG_FORMAT_RGB888, &params, fail_after, &calls, &stream) == LIMG_ERROR_UNSUPPORTED &&
          !stream && limg_jfif_write_tables(&params, fail_after, &calls) == LIMG_ERROR_UNSUPPORTED,
          "a stream cannot optimize its tables");
    params.flags |= LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES;
    CHECK(limg_jfif_encode_buffer(&IMAGE, &params, NULL, 0, &length) == LIMG_ERROR_UNSUPPORTED,
          "optimized tables cannot be omitted");
}

int main(void)
{
    printf("libimage option tests %s\n", limg_version());
    make_image();
    test_quality();
    test_tables();
    test_coefficients();
    test_no_color();
    test_optimal_tables();
    test_combinations();
    printf(g_failures ? "%d option test(s) failed.\n" : "All option tests passed.\n", g_failures);
    return g_failures != 0;
}
