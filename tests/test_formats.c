/**
 * @file test_formats.c
 * @brief Camera pixel formats and padded rows, in every entry point.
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

/* Exactly the bytes the API may touch, so that ASan sees any excess. */
static uint8_t *random_rows(size_t row, size_t stride, int32_t h)
{
    uint8_t *p = malloc(stride * (size_t)(h - 1) + row);
    if (!p) abort();
    for (size_t i = 0; i < stride * (size_t)(h - 1) + row; i++) p[i] = (uint8_t)next_random();
    return p;
}

static int discard(void *context, const uint8_t *data, size_t length)
{
    uint32_t *hash = context;
    while (length--) *hash = (*hash ^ *data++) * 16777619u;
    return 0;
}

static uint32_t jpg_hash(const limg_image_t *image, const limg_params_t *params)
{
    uint32_t hash = 2166136261u;
    return limg_jfif_encode(image, params, discard, &hash) == LIMG_SUCCESS ? hash : 0;
}

/* Same levels from limg_compress and same .jpg file. */
static int same_result(const limg_image_t *a, const limg_image_t *b, const limg_params_t *params)
{
    limg_compressed_t *x = NULL, *y = NULL;
    int same = limg_compress(a, params, &x) == LIMG_SUCCESS && limg_compress(b, params, &y) == LIMG_SUCCESS &&
               memcmp(x->y_quantized, y->y_quantized, (size_t)x->num_blocks_y * 256) == 0;
    if (same && x->num_blocks_chroma)
        same = memcmp(x->cb_quantized, y->cb_quantized, (size_t)x->num_blocks_chroma * 256) == 0 &&
               memcmp(x->cr_quantized, y->cr_quantized, (size_t)x->num_blocks_chroma * 256) == 0;
    limg_free_compressed(x);
    limg_free_compressed(y);
    return same && jpg_hash(a, params) != 0 && jpg_hash(a, params) == jpg_hash(b, params);
}

static void test_rgb565(int32_t w, int32_t h, const limg_params_t *params, int *ok)
{
    size_t row = (size_t)w * 2;
    uint8_t *le = random_rows(row, row, h), *be = malloc(row * h), *rgb = malloc((size_t)w * h * 3);
    if (!be || !rgb) abort();
    for (int32_t i = 0; i < w * h; i++) {
        int v = le[i * 2] | le[i * 2 + 1] << 8;
        be[i * 2] = le[i * 2 + 1];
        be[i * 2 + 1] = le[i * 2];
        /* Expand to 8 bits by repeating the high ones. */
        rgb[i * 3] = (uint8_t)((v >> 11) << 3 | v >> 13);
        rgb[i * 3 + 1] = (uint8_t)((v >> 5 & 63) << 2 | (v >> 9 & 3));
        rgb[i * 3 + 2] = (uint8_t)((v & 31) << 3 | (v >> 2 & 7));
    }
    limg_image_t reference = {.width = w, .height = h, .data = rgb};
    limg_image_t a = {.width = w, .height = h, .format = LIMG_FORMAT_RGB565, .data = le};
    limg_image_t b = {.width = w, .height = h, .format = LIMG_FORMAT_RGB565_BE, .data = be};
    *ok &= same_result(&reference, &a, params) && same_result(&reference, &b, params);
    free(le); free(be); free(rgb);
}

/* Skipping quantization and the transform leaves the samples themselves. */
static void test_yuv(void)
{
    static const int32_t W = 13, H = 10;
    size_t row = 28;
    uint8_t *yuyv = random_rows(row, row, H), *uyvy = malloc(row * H);
    int luma = 1, chroma = 1, subsampled = 1;
    if (!uyvy) abort();
    for (size_t i = 0; i < row * H; i++) uyvy[i] = yuyv[i ^ 1];

    for (int order = 0; order < 2; order++) for (int ss = 0; ss < 3; ss++) {
        limg_image_t image = {.width = W, .height = H, .data = order ? uyvy : yuyv,
                              .format = order ? LIMG_FORMAT_UYVY : LIMG_FORMAT_YUYV};
        limg_params_t params = {.quality_factor = 1, .dct_method = LIMG_DCT_IDENTITY,
                                .subsampling = (limg_subsampling_t)ss};
        limg_compressed_t *comp = NULL;
        if (limg_compress(&image, &params, &comp) != LIMG_SUCCESS) { luma = 0; break; }
        for (int32_t y = 0; y < H; y++) for (int32_t x = 0; x < W; x++) {
            const uint8_t *pair = yuyv + y * row + x / 2 * 4;
            int in = y % 8 * 8 + x % 8;
            luma &= comp->y_quantized[(y / 8 * 2 + x / 8) * 64 + in] == pair[x % 2 * 2] - 128;
            if (ss == LIMG_SUBSAMP_444) {
                chroma &= comp->cb_quantized[(y / 8 * 2 + x / 8) * 64 + in] == pair[1] - 128 &&
                          comp->cr_quantized[(y / 8 * 2 + x / 8) * 64 + in] == pair[3] - 128;
            } else if (ss == LIMG_SUBSAMP_422) {
                /* The camera already did this subsampling: no averaging error. */
                subsampled &= comp->cb_quantized[y / 8 * 64 + y % 8 * 8 + x / 2] == pair[1] - 128 &&
                              comp->cr_quantized[y / 8 * 64 + y % 8 * 8 + x / 2] == pair[3] - 128;
            }
        }
        limg_free_compressed(comp);
    }
    CHECK(luma, "YUYV and UYVY luma is used as is");
    CHECK(chroma, "YUV chroma is shared by each pair in 4:4:4");
    CHECK(subsampled, "YUV chroma is used as is in 4:2:2");
    free(yuyv); free(uyvy);
}

static void test_strides(void)
{
    int in = 1, out = 1, untouched = 1;
    for (int f = LIMG_FORMAT_RGB888; f <= LIMG_FORMAT_UYVY; f++) for (int ss = 0; ss < 3; ss++) {
        int32_t w = 35, h = 21;
        size_t row = limg_row_bytes(w, (limg_format_t)f), stride = row + 7;
        uint8_t *loose = random_rows(row, stride, h), *tight = malloc(row * h);
        limg_params_t params = {.quality_factor = 0.4f, .subsampling = (limg_subsampling_t)ss};
        if (!tight) abort();
        for (int32_t y = 0; y < h; y++) memcpy(tight + row * y, loose + stride * y, row);
        limg_image_t a = {.width = w, .height = h, .format = (limg_format_t)f, .data = tight};
        limg_image_t b = {.width = w, .height = h, .format = (limg_format_t)f, .data = loose, .stride = stride};
        in &= same_result(&a, &b, &params);

        limg_compressed_t *comp = NULL;
        limg_image_t *whole = NULL;
        if (limg_compress(&a, &params, &comp) != LIMG_SUCCESS || limg_decompress(comp, &whole) != LIMG_SUCCESS) abort();
        size_t out_row = limg_row_bytes(w, whole->format), out_stride = out_row + 9;
        uint8_t *target = malloc(out_stride * h);
        if (!target) abort();
        memset(target, 0xA5, out_stride * h);
        limg_image_t into = {.data = target, .stride = out_stride};
        out &= limg_decompress_into(comp, &into, out_stride * h) == LIMG_SUCCESS;
        for (int32_t y = 0; y < h; y++) {
            out &= memcmp(target + out_stride * y, whole->data + out_row * y, out_row) == 0;
            for (size_t i = out_row; i < out_stride; i++) untouched &= target[out_stride * y + i] == 0xA5;
        }
        free(target); free(loose); free(tight);
        limg_free_image(whole);
        limg_free_compressed(comp);
    }
    CHECK(in, "padded input rows change nothing, in any format");
    CHECK(out, "decoding into padded rows gives the same pixels");
    CHECK(untouched, "the padding of the output is left alone");
}

static void test_output_capacity(void)
{
    int exact = 1, refused = 1;
    for (int gray = 0; gray < 2; gray++) for (size_t pad = 0; pad < 4; pad += 3) {
        limg_image_t image = {.width = 19, .height = 11, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888};
        size_t row = limg_row_bytes(19, image.format), need = (row + pad) * 10 + row;
        limg_params_t params = {.quality_factor = 0.5f, .subsampling = LIMG_SUBSAMP_420};
        limg_compressed_t *comp = NULL;
        uint8_t *target = malloc(need);
        image.data = random_rows(row, row, 11);
        if (!target || limg_compress(&image, &params, &comp) != LIMG_SUCCESS) abort();
        exact &= limg_decoded_size(comp) == row * 11;
        memset(target, 0xA5, need);
        for (size_t capacity = 0; capacity < need; capacity++) {
            limg_image_t into = {.data = target, .stride = pad ? row + pad : 0};
            refused &= limg_decompress_into(comp, &into, capacity) == LIMG_ERROR_BUFFER_TOO_SMALL;
        }
        for (size_t i = 0; i < need; i++) refused &= target[i] == 0xA5;
        limg_image_t into = {.data = target, .stride = pad ? row + pad : 0};
        exact &= limg_decompress_into(comp, &into, need) == LIMG_SUCCESS;
        limg_free_compressed(comp);
        free(target); free(image.data);
    }
    CHECK(refused, "decoding refuses a short buffer without touching it");
    CHECK(exact, "decoding needs exactly the reported size");
}

int main(void)
{
    int ok = 1;
    printf("libimage pixel format tests %s\n", limg_version());

    CHECK(limg_row_bytes(5, LIMG_FORMAT_RGB888) == 15 && limg_row_bytes(5, LIMG_FORMAT_GRAY8) == 5 &&
          limg_row_bytes(5, LIMG_FORMAT_RGB565) == 10 && limg_row_bytes(5, LIMG_FORMAT_YUYV) == 12 &&
          limg_row_bytes(INT32_MAX, LIMG_FORMAT_UYVY) == (size_t)4294967296ull &&
          limg_row_bytes(0, LIMG_FORMAT_RGB888) == 0 && limg_row_bytes(5, (limg_format_t)6) == 0,
          "row sizes");
    for (int m = 0; m < LIMG_DCT_IDENTITY; m++) for (int ss = 0; ss < 3; ss++) {
        limg_params_t params = {.quality_factor = 0.4f, .dct_method = (limg_dct_method_t)m,
                                .subsampling = (limg_subsampling_t)ss};
        test_rgb565(33, 18, &params, &ok);
        test_rgb565(1, 1, &params, &ok);
    }
    CHECK(ok, "RGB565 in both byte orders equals its RGB888 expansion");
    test_yuv();
    test_strides();
    test_output_capacity();

    uint8_t pixels[64 * 3] = {0};
    limg_image_t image = {.width = 8, .height = 8, .data = pixels, .stride = 23};
    limg_params_t params = {.quality_factor = 1};
    limg_compressed_t *comp = NULL;
    limg_params_t optimized = {.quality_factor = 1, .flags = LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN};
    size_t length;
    CHECK(limg_compress(&image, &params, &comp) == LIMG_ERROR_INVALID_DIMENSIONS && comp == NULL &&
          limg_jfif_encode_buffer(&image, &params, NULL, 0, &length) == LIMG_ERROR_INVALID_DIMENSIONS &&
          limg_jfif_encode_buffer(&image, &optimized, NULL, 0, &length) == LIMG_ERROR_INVALID_DIMENSIONS,
          "a stride shorter than the row is rejected");
    image.stride = 0;
    image.format = (limg_format_t)6;
    CHECK(limg_compress(&image, &params, &comp) == LIMG_ERROR_INVALID_COLORSPACE &&
          jpg_hash(&image, &params) == 0, "an unknown format is rejected");

    printf(g_failures ? "%d format test(s) failed.\n" : "All format tests passed.\n", g_failures);
    return g_failures != 0;
}
