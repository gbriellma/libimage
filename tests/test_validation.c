/**
 * @file test_validation.c
 * @brief Validation suite for the canonical int32 codec.
 */

#include "libimage.h"
#include "core/internal.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, fmt, ...)                                                     \
    do {                                                                          \
        if (cond) {                                                               \
            printf("[ok] " fmt "\n", ##__VA_ARGS__);                              \
        } else {                                                                  \
            printf("[FAIL] " fmt "\n", ##__VA_ARGS__);                            \
            g_failures++;                                                         \
        }                                                                         \
    } while (0)

static limg_image_t *alloc_image(int32_t width, int32_t height,
                                 limg_format_t format)
{
    size_t nbytes;
    limg_image_t *img;

    img = (limg_image_t *)calloc(1, sizeof(*img));
    if (!img) return NULL;

    img->width = width;
    img->height = height;
    img->format = format;

    nbytes = (size_t)width * height * (format == LIMG_FORMAT_GRAY8 ? 1u : 3u);
    img->data = (uint8_t *)calloc(nbytes, 1);
    if (!img->data) {
        free(img);
        return NULL;
    }

    return img;
}

static limg_image_t *make_rgb_pattern(int32_t width, int32_t height)
{
    limg_image_t *img = alloc_image(width, height, LIMG_FORMAT_RGB888);
    int32_t x, y;

    if (!img) return NULL;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            size_t i = (size_t)(y * width + x) * 3u;
            img->data[i + 0] = (uint8_t)((13 * x + 7 * y) & 0xFF);
            img->data[i + 1] = (uint8_t)((3 * x + 17 * y + 40) & 0xFF);
            img->data[i + 2] = (uint8_t)((19 * x + 5 * y + 90) & 0xFF);
        }
    }

    return img;
}

static limg_image_t *make_gray_pattern(int32_t width, int32_t height)
{
    limg_image_t *img = alloc_image(width, height, LIMG_FORMAT_GRAY8);
    int32_t x, y;

    if (!img) return NULL;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            img->data[y * width + x] = (uint8_t)((11 * x + 9 * y + 23) & 0xFF);
        }
    }

    return img;
}

static double calc_psnr(const limg_image_t *orig, const limg_image_t *recon)
{
    double mse = 0.0;
    int32_t i, total, channels;

    if (!orig || !recon) return 0.0;
    if (orig->width != recon->width || orig->height != recon->height) return 0.0;

    channels = (orig->format == LIMG_FORMAT_GRAY8) ? 1 : 3;
    total = orig->width * orig->height * channels;

    for (i = 0; i < total; i++) {
        double diff = (double)orig->data[i] - (double)recon->data[i];
        mse += diff * diff;
    }
    mse /= (double)total;

    if (mse <= 1e-12) return 100.0;
    return 10.0 * log10((255.0 * 255.0) / mse);
}

static int arrays_equal(const int32_t *a, const int32_t *b, size_t n)
{
    return memcmp(a, b, n * sizeof(*a)) == 0;
}

static int32_t abs_i32(int32_t v)
{
    return (v < 0) ? -v : v;
}

static void test_silveira_j7_roundtrip(void)
{
    int32_t input[64];
    int32_t coeff[64];
    int32_t recon[64];
    const int32_t j7_col0[8] = {2, 2, 2, 1, 2, 2, 0, 0};
    int32_t max_err = 0;
    int basis_ok = 1;

    for (int i = 0; i < 64; i++)
        input[i] = (int32_t)((i * 37 + 19) % 255) - 128;

    limgi_dct_silveira_j7_2d(input, coeff);
    limgi_idct_silveira_j7_2d(coeff, recon);

    for (int i = 0; i < 64; i++) {
        int32_t err = abs_i32(recon[i] - input[i]);
        if (err > max_err) max_err = err;
    }

    CHECK(max_err == 0,
          "Silveira j=7 2D inverse exact without quantization (got %d)",
          (int)max_err);

    memset(input, 0, sizeof(input));
    input[0] = 1;
    limgi_dct_silveira_j7_2d(input, coeff);

    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int32_t expected = j7_col0[y] * j7_col0[x];
            if (coeff[y * 8 + x] != expected) {
                basis_ok = 0;
            }
        }
    }

    CHECK(basis_ok,
          "Silveira j=7 forward matches 2*T(a) basis column from Table 1");
}

static void test_silveira_class_codec_smoke(void)
{
    limg_dct_method_t methods[2] = {
        LIMG_DCT_SILVEIRA_J3, LIMG_DCT_SILVEIRA_J7
    };
    const char *names[2] = {
        "silveira_j3", "silveira_j7"
    };
    limg_image_t *img = make_rgb_pattern(16, 16);

    CHECK(img != NULL, "allocate RGB image for Silveira class smoke tests");
    if (!img) return;

    CHECK(LIMG_DCT_IDENTITY == 5, "LIMG_DCT_IDENTITY enum value is 5");

    for (int i = 0; i < 2; i++) {
        limg_compressed_t *comp = NULL;
        limg_image_t *recon = NULL;
        limg_params_t params = {0};
        limg_error_t err;

        params.quality_factor = 2.0f;
        params.dct_method = methods[i];
        params.subsampling = LIMG_SUBSAMP_444;
        params.flags = 0;

        err = limg_compress(img, &params, &comp);
        CHECK(err == LIMG_SUCCESS && comp != NULL,
              "compress RGB with %s", names[i]);
        if (err == LIMG_SUCCESS && comp) {
            err = limg_decompress(comp, &recon);
            CHECK(err == LIMG_SUCCESS && recon != NULL,
                  "decompress RGB with %s", names[i]);
        }

        limg_free_image(recon);
        limg_free_compressed(comp);
    }

    limg_free_image(img);
}

static void test_identity_gray_exact(void)
{
    limg_image_t *img = make_gray_pattern(19, 13);
    limg_compressed_t *comp = NULL;
    limg_image_t *recon = NULL;
    limg_params_t params = {0};
    limg_error_t err;

    CHECK(img != NULL, "allocate grayscale test image");
    if (!img) return;

    params.quality_factor = 1.0f;
    params.dct_method = LIMG_DCT_IDENTITY;
    params.subsampling = LIMG_SUBSAMP_444;
    params.flags = LIMG_FLAG_SKIP_QUANTIZATION | LIMG_FLAG_KEEP_COEFFS;

    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress grayscale identity");
    if (err == LIMG_SUCCESS && comp) {
        CHECK(comp->cb_quantized == NULL && comp->cr_quantized == NULL,
              "grayscale fast path omits chroma buffers");
        CHECK(comp->y_coeffs != NULL, "KEEP_COEFFS stores luma coefficients");
        err = limg_decompress(comp, &recon);
        CHECK(err == LIMG_SUCCESS && recon != NULL, "decompress grayscale identity");
        if (err == LIMG_SUCCESS && recon) {
            CHECK(recon->format == LIMG_FORMAT_GRAY8,
                  "grayscale decode preserves colorspace");
            CHECK(memcmp(img->data, recon->data, (size_t)img->width * img->height) == 0,
                  "grayscale identity + skip quantization is exact");
        }
    }

    limg_free_image(img);
    limg_free_image(recon);
    limg_free_compressed(comp);
}

static void test_rgb_roundtrip_subsampling(limg_subsampling_t subsampling)
{
    limg_image_t *img = make_rgb_pattern(23, 17);
    limg_compressed_t *comp = NULL;
    limg_image_t *recon = NULL;
    limg_params_t params = {0};
    limg_error_t err;
    uint32_t expected_kernel_calls;
    double psnr;
    double min_psnr;
    const char *label = subsampling == LIMG_SUBSAMP_444 ? "444"
                      : subsampling == LIMG_SUBSAMP_422 ? "422"
                      : "420";

    CHECK(img != NULL, "allocate RGB image for %s", label);
    if (!img) return;

    params.quality_factor = 2.0f;
    params.dct_method = LIMG_DCT_LOEFFLER;
    params.subsampling = subsampling;
    params.flags = 0;
    min_psnr = subsampling == LIMG_SUBSAMP_444 ? 17.0
             : subsampling == LIMG_SUBSAMP_422 ? 15.5
             : 14.5;

    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress RGB Loeffler %s", label);
    if (err == LIMG_SUCCESS && comp) {
        expected_kernel_calls = (uint32_t)(comp->num_blocks_y + 2 * comp->num_blocks_chroma);
        CHECK(comp->subsampling == subsampling, "compressed metadata stores subsampling %s", label);
        CHECK(comp->dct_kernel_calls == expected_kernel_calls,
              "DCT profiling counts all 8x8 blocks for %s", label);
        err = limg_decompress(comp, &recon);
        CHECK(err == LIMG_SUCCESS && recon != NULL, "decompress RGB Loeffler %s", label);
        CHECK(comp->idct_kernel_calls == expected_kernel_calls,
              "IDCT profiling counts all 8x8 blocks for %s", label);
        if (err == LIMG_SUCCESS && recon) {
            psnr = calc_psnr(img, recon);
            CHECK(psnr > min_psnr,
                  "RGB round-trip PSNR > %.1f dB for %s (got %.2f)",
                  min_psnr, label, psnr);
        }
    }

    limg_free_image(img);
    limg_free_image(recon);
    limg_free_compressed(comp);
}

static void test_skip_quantization_consistency(void)
{
    limg_image_t *img = make_rgb_pattern(16, 16);
    limg_compressed_t *comp = NULL;
    limg_params_t params = {0};
    limg_error_t err;
    size_t coeff_count;

    CHECK(img != NULL, "allocate RGB image for skip quantization");
    if (!img) return;

    params.quality_factor = 4.0f;
    params.dct_method = LIMG_DCT_MATRIX;
    params.subsampling = LIMG_SUBSAMP_444;
    params.flags = LIMG_FLAG_SKIP_QUANTIZATION | LIMG_FLAG_KEEP_COEFFS;

    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress with skip quantization");
    if (err == LIMG_SUCCESS && comp) {
        coeff_count = (size_t)comp->num_blocks_y * 64u;
        CHECK(comp->y_coeffs != NULL, "KEEP_COEFFS allocates Y coefficients");
        CHECK(arrays_equal(comp->y_coeffs, comp->y_quantized, coeff_count),
              "skip quantization keeps Y coefficients identical");
    }

    limg_free_image(img);
    limg_free_compressed(comp);
}

static void test_frame_roundtrip(void)
{
    limg_image_t *img = make_rgb_pattern(24, 16);
    limg_compressed_t *comp = NULL;
    limg_compressed_t *decoded = NULL;
    limg_compressed_t *decoded_payload = NULL;
    limg_image_t *recon = NULL;
    limg_params_t params = {0};
    limg_error_t err;
    int32_t frame_len;
    int32_t payload_len;
    uint8_t *frame_buf = NULL;
    uint8_t *payload_buf = NULL;
    size_t y_count, c_count;

    CHECK(img != NULL, "allocate RGB image for frame round-trip");
    if (!img) return;

    params.quality_factor = 2.0f;
    params.dct_method = LIMG_DCT_LOEFFLER;
    params.subsampling = LIMG_SUBSAMP_422;
    params.flags = 0;

    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress for frame round-trip");
    if (err != LIMG_SUCCESS || !comp) {
        limg_free_image(img);
        return;
    }

    int capacity = LIMG_FRAME_MINIMAL_HEADER_SIZE + 191 * (comp->num_blocks_y + 2 * comp->num_blocks_chroma);
    frame_buf = (uint8_t *)calloc(capacity, 1);
    CHECK(frame_buf != NULL, "allocate frame buffer");
    if (!frame_buf) goto cleanup;
    payload_buf = (uint8_t *)calloc(capacity, 1);
    CHECK(payload_buf != NULL, "allocate payload buffer");
    if (!payload_buf) goto cleanup;

    frame_len = limg_frame_minimal_encode(comp, frame_buf, capacity);
    CHECK(frame_len > LIMG_FRAME_MINIMAL_HEADER_SIZE, "frame encode succeeds");
    if (frame_len <= LIMG_FRAME_MINIMAL_HEADER_SIZE) goto cleanup;

    CHECK(frame_buf[0] == LIMG_FRAME_MAGIC, "frame header starts with magic");
    CHECK(frame_buf[1] == LIMG_FRAME_VERSION, "frame header version matches");
    CHECK((int32_t)(((uint32_t)frame_buf[2] << 24) |
                    ((uint32_t)frame_buf[3] << 16) |
                    ((uint32_t)frame_buf[4] << 8) |
                    (uint32_t)frame_buf[5]) == frame_len - LIMG_FRAME_MINIMAL_HEADER_SIZE,
          "frame header payload length matches encoded size");

    decoded = limg_frame_alloc_compressed(img->width, img->height,
                                          params.subsampling, comp->colorspace);
    CHECK(decoded != NULL, "frame alloc compressed context");
    if (!decoded) goto cleanup;

    decoded->quality_factor = params.quality_factor;
    decoded->dct_method = params.dct_method;
    decoded->flags = params.flags;

    CHECK(limg_frame_minimal_decode(frame_buf, frame_len, decoded) == frame_len,
          "frame decode succeeds with matching context");

    payload_len = limg_frame_payload_encode(comp, 0, payload_buf,
                                            capacity);
    CHECK(payload_len == frame_len - LIMG_FRAME_MINIMAL_HEADER_SIZE,
          "payload-only encode length matches framed payload");
    decoded_payload = limg_frame_alloc_compressed(img->width, img->height,
                                                  params.subsampling, comp->colorspace);
    CHECK(decoded_payload != NULL, "payload alloc compressed context");
    if (!decoded_payload) goto cleanup;
    decoded_payload->quality_factor = params.quality_factor;
    decoded_payload->dct_method = params.dct_method;
    decoded_payload->flags = params.flags;

    CHECK(limg_frame_payload_decode(payload_buf,
                                    payload_len, 0, decoded_payload) == payload_len,
          "payload-only decode succeeds with matching context");

    y_count = (size_t)comp->num_blocks_y * 64u;
    c_count = (size_t)comp->num_blocks_chroma * 64u;
    CHECK(arrays_equal(comp->y_quantized, decoded->y_quantized, y_count),
          "frame decode preserves Y quantized blocks");
    CHECK(arrays_equal(comp->cb_quantized, decoded->cb_quantized, c_count),
          "frame decode preserves Cb quantized blocks");
    CHECK(arrays_equal(comp->cr_quantized, decoded->cr_quantized, c_count),
          "frame decode preserves Cr quantized blocks");
    CHECK(arrays_equal(comp->y_quantized, decoded_payload->y_quantized, y_count),
          "payload decode preserves Y quantized blocks");
    CHECK(arrays_equal(comp->cb_quantized, decoded_payload->cb_quantized, c_count),
          "payload decode preserves Cb quantized blocks");
    CHECK(arrays_equal(comp->cr_quantized, decoded_payload->cr_quantized, c_count),
          "payload decode preserves Cr quantized blocks");

    err = limg_decompress(decoded, &recon);
    CHECK(err == LIMG_SUCCESS && recon != NULL, "decompress decoded frame");

cleanup:
    limg_free_image(img);
    limg_free_image(recon);
    limg_free_compressed(decoded);
    limg_free_compressed(decoded_payload);
    limg_free_compressed(comp);
    free(frame_buf);
    free(payload_buf);
}

static void test_frame_rejects_invalid_inputs(void)
{
    limg_image_t *img = make_rgb_pattern(16, 16);
    limg_compressed_t *comp = NULL;
    limg_compressed_t *wrong_ctx = NULL;
    limg_params_t params = {0};
    limg_error_t err;
    int32_t frame_len;
    uint8_t *frame_buf = NULL;

    CHECK(img != NULL, "allocate RGB image for invalid frame tests");
    if (!img) return;

    params.quality_factor = 2.0f;
    params.dct_method = LIMG_DCT_LOEFFLER;
    params.subsampling = LIMG_SUBSAMP_444;
    params.flags = 0;

    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress for invalid frame tests");
    if (err != LIMG_SUCCESS || !comp) {
        limg_free_image(img);
        return;
    }

    int capacity = LIMG_FRAME_MINIMAL_HEADER_SIZE + 191 * (comp->num_blocks_y + 2 * comp->num_blocks_chroma);
    frame_buf = (uint8_t *)calloc(capacity, 1);
    CHECK(frame_buf != NULL, "allocate invalid-frame buffer");
    if (!frame_buf) goto cleanup;

    frame_len = limg_frame_minimal_encode(comp, frame_buf, capacity);
    CHECK(frame_len > 0, "encode frame for invalid input checks");
    if (frame_len <= 0) goto cleanup;

    wrong_ctx = limg_frame_alloc_compressed(img->width, img->height,
                                            LIMG_SUBSAMP_444, LIMG_COLORSPACE_GRAYSCALE);
    CHECK(wrong_ctx != NULL, "allocate mismatched frame context");
    if (wrong_ctx) {
        CHECK(limg_frame_minimal_decode(frame_buf, frame_len, wrong_ctx) < 0,
              "frame decode rejects mismatched grayscale context");
        limg_free_compressed(wrong_ctx);
        wrong_ctx = NULL;
    }

    frame_buf[0] ^= 0x01;
    wrong_ctx = limg_frame_alloc_compressed(img->width, img->height,
                                            params.subsampling, comp->colorspace);
    CHECK(wrong_ctx != NULL, "allocate valid frame context");
    if (wrong_ctx) {
        CHECK(limg_frame_minimal_decode(frame_buf, frame_len, wrong_ctx) < 0,
              "frame decode rejects invalid magic");
        limg_free_compressed(wrong_ctx);
        wrong_ctx = NULL;
    }
    frame_buf[0] ^= 0x01;

    wrong_ctx = limg_frame_alloc_compressed(img->width, img->height,
                                            params.subsampling, comp->colorspace);
    CHECK(wrong_ctx != NULL, "allocate valid frame context for truncation");
    if (wrong_ctx) {
        CHECK(limg_frame_minimal_decode(frame_buf, frame_len - 1, wrong_ctx) < 0,
              "frame decode rejects truncated payload");
        limg_free_compressed(wrong_ctx);
    }

cleanup:
    limg_free_image(img);
    limg_free_compressed(comp);
    free(frame_buf);
}

static void test_invalid_parameter_validation(void)
{
    limg_image_t *img = make_rgb_pattern(16, 16);
    limg_compressed_t *comp = NULL;
    limg_params_t params = {0};
    limg_error_t err;

    CHECK(img != NULL, "allocate RGB image for invalid-parameter tests");
    if (!img) return;

    params.quality_factor = 2.0f;
    params.dct_method = LIMG_DCT_LOEFFLER;
    params.subsampling = LIMG_SUBSAMP_444;
    params.flags = 0;

    params.subsampling = (limg_subsampling_t)99;
    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_ERROR_INVALID_SUBSAMPLING,
          "compress rejects invalid subsampling with explicit error");

    params.subsampling = LIMG_SUBSAMP_444;
    params.quality_factor = NAN;
    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_ERROR_INVALID_QUALITY,
          "compress rejects NaN quality factor");

    params.quality_factor = -1.0f;
    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_ERROR_INVALID_QUALITY,
          "compress rejects non-positive quality factor");

    params.quality_factor = 2.0f;
    err = limg_compress(img, &params, &comp);
    CHECK(err == LIMG_SUCCESS && comp != NULL, "compress succeeds for validation baseline");
    if (err == LIMG_SUCCESS && comp) {
        limg_subsampling_t saved_subsampling = comp->subsampling;
        limg_colorspace_t saved_colorspace = comp->colorspace;
        float saved_quality = comp->quality_factor;

        comp->subsampling = (limg_subsampling_t)99;
        err = limg_decompress(comp, NULL);
        CHECK(err == LIMG_ERROR_NULL_POINTER, "decompress still checks null output pointer first");

        {
            limg_image_t *recon = NULL;
            err = limg_decompress(comp, &recon);
            CHECK(err == LIMG_ERROR_INVALID_SUBSAMPLING,
                  "decompress rejects invalid subsampling");
            limg_free_image(recon);
        }

        comp->subsampling = saved_subsampling;
        comp->colorspace = (limg_colorspace_t)99;
        {
            limg_image_t *recon = NULL;
            err = limg_decompress(comp, &recon);
            CHECK(err == LIMG_ERROR_INVALID_COLORSPACE,
                  "decompress rejects invalid colorspace");
            limg_free_image(recon);
        }

        comp->colorspace = saved_colorspace;
        comp->quality_factor = NAN;
        {
            limg_image_t *recon = NULL;
            err = limg_decompress(comp, &recon);
            CHECK(err == LIMG_ERROR_INVALID_QUALITY,
                  "decompress rejects invalid quality factor");
            limg_free_image(recon);
        }

        comp->quality_factor = saved_quality;
    }

    CHECK(limg_frame_alloc_compressed(16, 16, (limg_subsampling_t)99, LIMG_COLORSPACE_RGB) == NULL,
          "frame alloc rejects invalid subsampling");
    CHECK(limg_frame_alloc_compressed(16, 16, LIMG_SUBSAMP_444, (limg_colorspace_t)99) == NULL,
          "frame alloc rejects invalid colorspace");
    CHECK(limg_frame_alloc_compressed(INT32_MAX, INT32_MAX,
                                      LIMG_SUBSAMP_444, LIMG_COLORSPACE_RGB) == NULL,
          "frame alloc rejects overflowing block geometry");

    limg_free_compressed(comp);
    limg_free_image(img);
}

static void test_transform_quantization_regressions(void)
{
    int32_t block[64], output[64], table[64];
    for (int i = 0; i < 64; ++i) block[i] = 2;

    limgi_dct_matrix_2d(block, output);
    CHECK(output[0] == 16, "Matrix preserves orthonormal DC before rounding");
    limgi_dct_loeffler_2d(block, output);
    CHECK(output[0] == 16, "Loeffler preserves orthonormal DC before rounding");

    limgi_scale_quant_table(limgi_Q50_LUMA, 0.2f, table);
    CHECK(table[2] == 2, "quantization preserves decimal factor 0.2");
    for (int i = 0; i < 64; ++i) table[i] = 3;
    block[1] = -2;
    limgi_quantize(block, table, 64, output);
    CHECK(output[0] == 1 && output[1] == -1, "signed quantization rounds symmetrically");

    for (int i = 0; i < 64; ++i) table[i] = 1;
    limgi_apply_approx_norm_correction(table);
    CHECK(table[1] == 7 && table[8] == 7, "RDCT quantization preserves transpose symmetry");

    uint8_t serialized[191];
    block[0] = 32768;
    CHECK(limg_rle_encode(block, 1, serialized, sizeof(serialized)) == -1,
          "RLE rejects coefficients beyond int16");
}

int main(void)
{
    printf("libimage validation suite %s\n", limg_version());

    test_transform_quantization_regressions();
    test_identity_gray_exact();
    test_silveira_j7_roundtrip();
    test_silveira_class_codec_smoke();
    test_rgb_roundtrip_subsampling(LIMG_SUBSAMP_444);
    test_rgb_roundtrip_subsampling(LIMG_SUBSAMP_422);
    test_rgb_roundtrip_subsampling(LIMG_SUBSAMP_420);
    test_skip_quantization_consistency();
    test_frame_roundtrip();
    test_frame_rejects_invalid_inputs();
    test_invalid_parameter_validation();

    if (g_failures == 0) {
        printf("All validation tests passed.\n");
        return 0;
    }

    printf("%d validation test(s) failed.\n", g_failures);
    return 1;
}
