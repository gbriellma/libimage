/**
 * @file test_reduced_build.c
 * @brief A library built with the RDCT alone: it works, and says what is missing.
 */

#include "libimage.h"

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

int main(void)
{
    static uint8_t pixels[32 * 32 * 3], file[16384], frame[65536];
    limg_image_t image = {.width = 32, .height = 32, .data = pixels}, *decoded = NULL;
    limg_params_t params = {.quality = 80, .dct_method = LIMG_DCT_RDCT};
    limg_compressed_t *comp = NULL, *back = NULL;
    size_t length = 0;
    int refused = 1;

    printf("libimage reduced build tests %s\n", limg_version());
    for (size_t i = 0; i < sizeof(pixels); i++) pixels[i] = (uint8_t)(i / 24);

    CHECK(limg_compress(&image, &params, &comp) == LIMG_SUCCESS &&
          limg_frame_encode(comp, LIMG_FRAME_HUFFMAN, frame, sizeof(frame), &length) == LIMG_SUCCESS &&
          limg_frame_decode(frame, length, NULL, &back) == LIMG_SUCCESS &&
          limg_decompress(back, &decoded) == LIMG_SUCCESS &&
          limg_jfif_encode_buffer(&image, &params, file, sizeof(file), &length) == LIMG_SUCCESS,
          "the transform that was kept works in every path");
    limg_free_image(decoded);
    decoded = NULL;

    comp->flags |= LIMG_FLAG_LEGACY_DECODE;
    CHECK(limg_decompress(comp, &decoded) == LIMG_ERROR_UNSUPPORTED && !decoded, "legacy decoding is reported as missing");
    comp->flags = 0;
    params.flags = LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN;
    CHECK(limg_jfif_encode_buffer(&image, &params, file, sizeof(file), &length) == LIMG_ERROR_UNSUPPORTED,
          "table optimization is reported as missing");
    params.flags = 0;

    for (int m = 0; m <= LIMG_DCT_IDENTITY; m++) {
        limg_compressed_t *none = NULL;
        if (m == LIMG_DCT_RDCT) continue;
        params.dct_method = comp->dct_method = (limg_dct_method_t)m;
        refused &= limg_compress(&image, &params, &none) == LIMG_ERROR_UNSUPPORTED && !none &&
                   limg_decompress(comp, &decoded) == LIMG_ERROR_UNSUPPORTED && !decoded &&
                   limg_jfif_encode_buffer(&image, &params, file, sizeof(file), &length) ==
                       (m == LIMG_DCT_IDENTITY ? LIMG_ERROR_INVALID_METHOD : LIMG_ERROR_UNSUPPORTED);
    }
    CHECK(refused, "the other transforms are reported as missing");
    CHECK(back->dct_kernel_calls == 0 && back->idct_kernel_calls == 0, "nothing is measured");

    limg_free_compressed(back);
    limg_free_compressed(comp);
    printf(g_failures ? "%d reduced build test(s) failed.\n" : "All reduced build tests passed.\n", g_failures);
    return g_failures != 0;
}
