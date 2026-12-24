/**
 * @file test_libjpeg.c
 * @brief Decodes the .jpg output with libjpeg, an independent implementation.
 */

#include <stdio.h>
#include <jpeglib.h>

#include "libimage.h"
#include "core/internal.h"

#include <math.h>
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

static const char *METHODS[] = {"Loeffler", "Matrix", "RDCT", "Silveira j=3", "Silveira j=7"};

static uint32_t g_seed = 2463534242u;
static uint32_t next_random(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* noise = 0: smooth colored waves. noise = 1: every byte is 0 or 255. */
static uint8_t *make_pixels(int w, int h, int channels, int noise)
{
    uint8_t *p = malloc((size_t)w * h * channels);
    if (!p) abort();
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int c = 0; c < channels; c++)
                p[((size_t)y * w + x) * channels + c] = noise ? (next_random() & 1 ? 255 : 0)
                    : (uint8_t)lround(128 + 60 * sin(x / 9.0 + c) + 50 * cos(y / 13.0 - c));
    return p;
}

/* libjpeg only warns about corrupt data, so count the warnings. */
static long decode(const uint8_t *file, size_t length, int w, int h, int channels, uint8_t *pixels)
{
    struct jpeg_decompress_struct d;
    struct jpeg_error_mgr err;
    long warnings;
    d.err = jpeg_std_error(&err);
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, file, length);
    jpeg_read_header(&d, TRUE);
    jpeg_start_decompress(&d);
    if ((int)d.output_width != w || (int)d.output_height != h || d.output_components != channels) return -1;
    while (d.output_scanline < d.output_height) {
        JSAMPROW row = pixels + (size_t)d.output_scanline * w * channels;
        jpeg_read_scanlines(&d, &row, 1);
    }
    jpeg_finish_decompress(&d);
    warnings = err.num_warnings;
    jpeg_destroy_decompress(&d);
    return warnings;
}

/* Largest difference between the levels in the file and those of limg_compress. */
static int level_difference(const uint8_t *file, size_t length, const limg_compressed_t *comp)
{
    struct jpeg_decompress_struct d;
    struct jpeg_error_mgr err;
    const int32_t *planes[3] = {comp->y_quantized, comp->cb_quantized, comp->cr_quantized};
    int worst = 0;
    d.err = jpeg_std_error(&err);
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, file, length);
    jpeg_read_header(&d, TRUE);
    jvirt_barray_ptr *arrays = jpeg_read_coefficients(&d);
    for (int c = 0; c < d.num_components; c++) {
        /* limg_compress stores only the blocks that hold pixels. */
        int across = c == 0 ? (comp->width + 7) / 8
                            : (comp->width + (comp->subsampling ? 15 : 7)) / (comp->subsampling ? 16 : 8);
        int blocks = c == 0 ? comp->num_blocks_y : comp->num_blocks_chroma;
        for (int b = 0; b < blocks; b++) {
            JBLOCKARRAY row = d.mem->access_virt_barray((j_common_ptr)&d, arrays[c], (JDIMENSION)(b / across), 1, FALSE);
            for (int i = 0; i < 64; i++) {
                int diff = abs(row[0][b % across][i] - planes[c][b * 64 + i]);
                if (diff > worst) worst = diff;
            }
        }
    }
    jpeg_finish_decompress(&d);
    jpeg_destroy_decompress(&d);
    return worst;
}

static double psnr(const uint8_t *a, const uint8_t *b, size_t n)
{
    double sum = 0;
    for (size_t i = 0; i < n; i++) sum += (a[i] - b[i]) * (double)(a[i] - b[i]);
    return sum == 0 ? 99.0 : 10 * log10(255.0 * 255.0 * n / sum);
}

/* An approximate transform read with the exact inverse DCT loses quality even
 * without quantization. This computes that limit in double precision. */
static double ideal_psnr(int method, const uint8_t *gray, int w, int h)
{
    double basis[8][8], norm[8], sum = 0;
    void (*forward)(const int32_t *, int32_t *) = limgi_forward_dct((limg_dct_method_t)method);
    int32_t block[64], coeffs[64];

    for (int u = 0; u < 8; u++) {
        for (int x = 0; x < 8; x++)
            basis[u][x] = (u ? 0.5 : sqrt(0.125)) * cos((2 * x + 1) * u * acos(-1) / 16);
        /* Row norm of the kernel, read from its response to impulses. */
        double energy = 0;
        for (int i = 0; i < 64; i++) {
            memset(block, 0, sizeof(block));
            block[i] = 1024;
            forward(block, coeffs);
            energy += pow(coeffs[u * 9] / 1024.0, 2);
        }
        norm[u] = sqrt(sqrt(energy));
    }
    for (int by = 0; by < h; by += 8) for (int bx = 0; bx < w; bx += 8) {
        for (int i = 0; i < 64; i++) block[i] = gray[(by + i / 8) * w + bx + i % 8] - 128;
        forward(block, coeffs);
        for (int i = 0; i < 64; i++) {
            double value = 0;
            for (int c = 0; c < 64; c++)
                value += coeffs[c] / (norm[c / 8] * norm[c % 8]) * basis[c / 8][i / 8] * basis[c % 8][i % 8];
            sum += pow(value - block[i], 2);
        }
    }
    return 10 * log10(255.0 * 255.0 * w * h / sum);
}

/* ========== Reduced files ========== */

typedef struct { uint8_t *data; size_t length; } file_t;

static file_t encode(const limg_image_t *image, limg_params_t params)
{
    file_t f = {0};
    limg_jfif_encode_buffer(image, &params, NULL, 0, &f.length);
    f.data = malloc(f.length + 1);
    if (!f.data) abort();
    if (limg_jfif_encode_buffer(image, &params, f.data, f.length, &f.length) != LIMG_SUCCESS) f.length = 0;
    return f;
}

static int append(void *context, const uint8_t *data, size_t length)
{
    file_t *f = context;
    f->data = realloc(f->data, f->length + length);
    if (!f->data) abort();
    memcpy(f->data + f->length, data, length);
    f->length += length;
    return 0;
}

/* Tables once, then the abbreviated file, on the same decompressor (T.81 B.5). */
static long decode_abbreviated(file_t tables, file_t file, uint8_t *pixels, int w, int channels)
{
    struct jpeg_decompress_struct d;
    struct jpeg_error_mgr err;
    long warnings;
    d.err = jpeg_std_error(&err);
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, tables.data, tables.length);
    if (jpeg_read_header(&d, FALSE) != JPEG_HEADER_TABLES_ONLY) return -1;
    jpeg_mem_src(&d, file.data, file.length);
    jpeg_read_header(&d, TRUE);
    jpeg_start_decompress(&d);
    while (d.output_scanline < d.output_height) {
        JSAMPROW row = pixels + (size_t)d.output_scanline * w * channels;
        jpeg_read_scanlines(&d, &row, 1);
    }
    jpeg_finish_decompress(&d);
    warnings = err.num_warnings;
    jpeg_destroy_decompress(&d);
    return warnings;
}

static void test_reduced_files(void)
{
    enum { W = 90, H = 70 };
    const uint32_t both = LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES | LIMG_FLAG_JPG_OMIT_QUANT_TABLES;
    static uint8_t expected[W * H * 3], actual[W * H * 3];
    int app0 = 1, abbreviated = 1, joined = 1, optimized = 1, smaller = 1;
    size_t whole = 0, reduced = 0, best = 0;

    for (int noise = 0; noise < 2; noise++) for (int gray = 0; gray < 2; gray++)
    for (int ss = 0; ss < 3; ss++) for (int q = 5; q <= 100; q += 19) {
        int channels = gray ? 1 : 3;
        limg_image_t image = {.width = W, .height = H, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888,
                              .data = make_pixels(W, H, channels, noise)};
        limg_params_t params = {.quality = q, .subsampling = (limg_subsampling_t)ss};
        size_t n = (size_t)W * H * channels;
        file_t full = encode(&image, params), tables = {0}, join = {0};
        if (decode(full.data, full.length, W, H, channels, expected) != 0) abort();

        params.flags = LIMG_FLAG_JPG_OMIT_APP0;
        file_t f = encode(&image, params);
        app0 &= f.length + 18 == full.length && decode(f.data, f.length, W, H, channels, actual) == 0 &&
                memcmp(expected, actual, n) == 0;
        free(f.data);

        params.flags = both | LIMG_FLAG_JPG_OMIT_APP0;
        f = encode(&image, params);
        if (limg_jfif_write_tables(&params, append, &tables) != LIMG_SUCCESS) abort();
        abbreviated &= tables.length == 574 && f.length + 18 + (gray ? 285 : 570) == full.length &&
                       decode_abbreviated(tables, f, actual, W, channels) == 0 && memcmp(expected, actual, n) == 0;
        append(&join, tables.data, tables.length - 2);
        append(&join, f.data + 2, f.length - 2);
        joined &= decode(join.data, join.length, W, H, channels, actual) == 0 && memcmp(expected, actual, n) == 0;
        if (q == 24 && !noise && !gray && ss == 2) { whole = full.length; reduced = f.length; }
        free(f.data); free(tables.data); free(join.data);

        params.flags = LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN;
        f = encode(&image, params);
        optimized &= decode(f.data, f.length, W, H, channels, actual) == 0 && memcmp(expected, actual, n) == 0;
        smaller &= f.length > 0 && f.length < full.length;
        if (q == 24 && !noise && !gray && ss == 2) best = f.length;
        free(f.data); free(full.data); free(image.data);
    }
    CHECK(app0, "without APP0 the pixels are the same, in 18 bytes less");
    CHECK(abbreviated, "tables sent once: %zu bytes become %zu", whole, reduced);
    CHECK(joined, "tables and an abbreviated file join into a complete one");
    CHECK(optimized, "optimized Huffman tables give the same pixels");
    CHECK(smaller, "optimized files are always smaller: %zu bytes become %zu", whole, best);
}

int main(void)
{
    static const int SIZES[][2] = {{1, 1}, {7, 17}, {16, 16}, {65, 33}, {128, 96}};
    static const float FACTORS[] = {0.01f, 0.1f, 0.5f, 2.0f, 32.0f};

    printf("libimage .jpg interoperability %s\n", limg_version());
    for (int m = 0; m < 5; m++) {
        int files = 0, clean = 1, worst_level = 0;
        double reached = 0, limit = 99;
        for (size_t z = 0; z < 5; z++) for (int ss = 0; ss < 3; ss++) for (int gray = 0; gray < 2; gray++)
        for (int noise = 0; noise < 2; noise++) for (int k = 0; k < 5; k++) {
            int w = SIZES[z][0], h = SIZES[z][1], channels = gray ? 1 : 3;
            size_t n = (size_t)w * h * channels, length = 0;
            uint8_t *pixels = make_pixels(w, h, channels, noise), *decoded = malloc(n), *file;
            limg_image_t image = {.width = w, .height = h, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888, .data = pixels};
            limg_params_t params = {.quality_factor = FACTORS[k], .dct_method = (limg_dct_method_t)m, .subsampling = (limg_subsampling_t)ss};
            limg_compressed_t *comp = NULL;

            limg_jfif_encode_buffer(&image, &params, NULL, 0, &length);
            file = malloc(length);
            if (!file || !decoded) abort();
            if (limg_jfif_encode_buffer(&image, &params, file, length, &length) != LIMG_SUCCESS) clean = 0;
            else if (decode(file, length, w, h, channels, decoded) != 0) clean = 0;
            files++;
            /* Above k = 2 the steps saturate at 255; noise at k = 0.01 also
             * exceeds the baseline range of AC levels. */
            if (FACTORS[k] <= 2.0f && !(noise && FACTORS[k] < 0.1f) &&
                    limg_compress(&image, &params, &comp) == LIMG_SUCCESS) {
                int diff = level_difference(file, length, comp);
                if (diff > worst_level) worst_level = diff;
            }
            if (!noise && gray && k == 0 && w == 128) {
                reached = psnr(pixels, decoded, n);
                limit = ideal_psnr(m, pixels, w, h);
            }
            limg_free_compressed(comp);
            free(pixels); free(decoded); free(file);
        }
        CHECK(clean, "%s: libjpeg decodes %d files without warnings", METHODS[m], files);
        if (m <= LIMG_DCT_MATRIX)
            CHECK(worst_level == 0, "%s: the file holds the levels of limg_compress", METHODS[m]);
        /* Rounding to 8 bits and to q = 1 limits the exact transforms. */
        if (limit > 50) limit = 50;
        CHECK(reached > limit - 0.5, "%s: %.1f dB with all steps equal to 1, limit %.1f dB",
              METHODS[m], reached, limit);
    }
    test_reduced_files();
    printf(g_failures ? "%d interoperability test(s) failed.\n" : "All interoperability tests passed.\n", g_failures);
    return g_failures != 0;
}
