/**
 * @file test_frame_v4.c
 * @brief Self-describing frame: round trip, corruption and hostile headers.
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

#define CAPACITY 65536

/* Bitwise CRC-32, written apart from the library's table version. */
static uint32_t reference_crc(const uint8_t *p, size_t n)
{
    uint32_t crc = ~0u;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = crc & 1 ? crc >> 1 ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void seal_header(uint8_t *frame)
{
    uint32_t crc = reference_crc(frame, 22);
    for (int i = 0; i < 4; i++) frame[22 + i] = (uint8_t)(crc >> (24 - 8 * i));
}

static limg_compressed_t *compress(int32_t w, int32_t h, int gray, int method, int ss, uint32_t flags)
{
    uint8_t *pixels = malloc((size_t)w * h * 3);
    limg_image_t image = {.width = w, .height = h, .format = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality_factor = 0.37f, .dct_method = (limg_dct_method_t)method, .subsampling = (limg_subsampling_t)ss, .flags = flags};
    limg_compressed_t *comp = NULL;
    if (!pixels) abort();
    for (int32_t i = 0; i < w * h * 3; i++) pixels[i] = (uint8_t)(i * 7 / 3 + (i >> 5) * 11);
    if (limg_compress(&image, &params, &comp) != LIMG_SUCCESS) abort();
    free(pixels);
    return comp;
}

static int same_image(limg_compressed_t *a, limg_compressed_t *b)
{
    limg_image_t *x = NULL, *y = NULL;
    int same = limg_decompress(a, &x) == LIMG_SUCCESS && limg_decompress(b, &y) == LIMG_SUCCESS &&
               x->width == y->width && x->height == y->height && x->format == y->format &&
               memcmp(x->data, y->data, (size_t)x->width * x->height *
                      (x->format == LIMG_FORMAT_RGB888 ? 3 : 1)) == 0;
    limg_free_image(x);
    limg_free_image(y);
    return same;
}

static void test_round_trip(uint8_t *frame)
{
    static const uint32_t FLAGS[] = {0, LIMG_FLAG_SKIP_QUANTIZATION, LIMG_FLAG_KEEP_COEFFS};
    int ok = 1, total = 0;
    for (int method = 0; method <= LIMG_DCT_IDENTITY; method++)
    for (int ss = 0; ss < 3; ss++) for (int gray = 0; gray < 2; gray++) for (int f = 0; f < 3; f++) {
        limg_compressed_t *comp = compress(37, 21, gray, method, ss, FLAGS[f]), *back = NULL;
        limg_frame_info_t info;
        size_t length = 0;
        total++;
        ok &= limg_frame_v4_encode(comp, frame, CAPACITY, &length) == LIMG_SUCCESS &&
              limg_frame_v4_info(frame, LIMG_FRAME_V4_HEADER_SIZE, &info) == LIMG_SUCCESS &&
              info.frame_size == length && info.width == 37 && info.height == 21 &&
              info.quality_factor == comp->quality_factor && (int)info.dct_method == method &&
              limg_frame_v4_decode(frame, length, &back) == LIMG_SUCCESS && same_image(comp, back);
        limg_free_compressed(back);
        limg_free_compressed(comp);
    }
    CHECK(ok, "%d frames decode without outside parameters", total);

    limg_compressed_t *comp = compress(16, 16, 0, LIMG_DCT_RDCT, 0, 0), *back = NULL;
    size_t length = 0;
    comp->flags |= LIMG_FLAG_LEGACY_DECODE;
    CHECK(limg_frame_v4_encode(comp, frame, CAPACITY, &length) == LIMG_SUCCESS &&
          limg_frame_v4_decode(frame, length, &back) == LIMG_SUCCESS &&
          (back->flags & LIMG_FLAG_LEGACY_DECODE) && same_image(comp, back),
          "data from an older frame keeps its rounding");
    limg_free_compressed(back);
    limg_free_compressed(comp);
}

static void test_corruption(uint8_t *frame)
{
    limg_compressed_t *comp = compress(24, 16, 0, LIMG_DCT_SILVEIRA_J7, LIMG_SUBSAMP_420, 0), *back;
    limg_frame_info_t info;
    size_t length = 0, needed;
    int detected = 1, truncated = 1, small = 1;

    if (limg_frame_v4_encode(comp, frame, CAPACITY, &length) != LIMG_SUCCESS) abort();
    CHECK(reference_crc((const uint8_t *)"123456789", 9) == 0xCBF43926u &&
          reference_crc(frame, 22) == ((uint32_t)frame[22] << 24 | (uint32_t)frame[23] << 16 |
                                       (uint32_t)frame[24] << 8 | frame[25]),
          "checksum is the standard CRC-32");
    for (size_t bit = 0; bit < length * 8; bit++) {
        frame[bit / 8] ^= (uint8_t)(1u << bit % 8);
        detected &= limg_frame_v4_decode(frame, length, &back) != LIMG_SUCCESS && back == NULL;
        frame[bit / 8] ^= (uint8_t)(1u << bit % 8);
    }
    CHECK(detected, "any single flipped bit out of %zu is detected", length * 8);

    for (size_t n = 0; n < length; n++) {
        uint8_t *exact = malloc(n + 1);     /* lets ASan see a read past the end */
        if (!exact) abort();
        memcpy(exact, frame, n);
        exact = realloc(exact, n ? n : 1);
        truncated &= limg_frame_v4_decode(exact, n, &back) == LIMG_ERROR_INVALID_FRAME;
        small &= limg_frame_v4_encode(comp, exact, n, &needed) == LIMG_ERROR_BUFFER_TOO_SMALL;
        free(exact);
    }
    CHECK(truncated, "truncated frames are rejected");
    CHECK(small, "short output buffers are rejected");
    comp->y_quantized[0] = 40000;
    CHECK(limg_frame_v4_encode(comp, frame, CAPACITY, &needed) == LIMG_ERROR_INVALID_FRAME,
          "levels beyond 16 bits are not blamed on the buffer");
    comp->y_quantized[0] = 0;
    if (limg_frame_v4_encode(comp, frame, CAPACITY, &length) != LIMG_SUCCESS) abort();
    CHECK(limg_frame_decode(frame, (int32_t)length, comp) < 0, "v3 decoder refuses a v4 frame");

    /* Correct checksum, hostile contents: a huge image in a small frame. */
    if (limg_frame_v4_encode(comp, frame, CAPACITY, &length) != LIMG_SUCCESS) abort();
    frame[6] = 0; frame[7] = 0; frame[8] = 0xFF; frame[9] = 0xFF;
    frame[10] = 0; frame[11] = 0; frame[12] = 0xFF; frame[13] = 0xFF;
    seal_header(frame);
    CHECK(limg_frame_v4_info(frame, length, &info) == LIMG_ERROR_INVALID_FRAME,
          "dimensions that the payload cannot fill are rejected before allocating");
    limg_free_compressed(comp);

    static const struct { int offset; uint8_t value; limg_error_t error; const char *name; } BAD[] = {
        {6, 0x80, LIMG_ERROR_INVALID_DIMENSIONS, "negative width"},
        {14, 0xFF, LIMG_ERROR_INVALID_QUALITY, "negative quality factor"},
        {18, 6, LIMG_ERROR_INVALID_METHOD, "unknown transform"},
        {19, 2, LIMG_ERROR_INVALID_COLORSPACE, "unknown color space"},
        {20, 3, LIMG_ERROR_INVALID_SUBSAMPLING, "unknown subsampling"},
        {21, 2, LIMG_ERROR_INVALID_FRAME, "unknown flag"},
        {2, 0xFF, LIMG_ERROR_INVALID_FRAME, "payload above the limit"},
    };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        comp = compress(8, 8, 0, 0, 0, 0);
        if (limg_frame_v4_encode(comp, frame, CAPACITY, &length) != LIMG_SUCCESS) abort();
        frame[BAD[i].offset] = BAD[i].value;
        seal_header(frame);
        CHECK(limg_frame_v4_info(frame, length, &info) == BAD[i].error, "rejects %s", BAD[i].name);
        limg_free_compressed(comp);
    }
}

int main(void)
{
    uint8_t *frame = malloc(CAPACITY);
    if (!frame) return 1;
    printf("libimage frame v4 tests %s\n", limg_version());
    test_round_trip(frame);
    test_corruption(frame);
    free(frame);
    printf(g_failures ? "%d frame test(s) failed.\n" : "All frame tests passed.\n", g_failures);
    return g_failures != 0;
}
