/* The coefficients of a block before and after quantization, in rows and in zig-zag order. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint8_t *pixels = make_picture(64, 64);
    limg_image_t image = {.width = 64, .height = 64, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75, .flags = LIMG_FLAG_KEEP_COEFFS};
    limg_compressed_t *compressed;
    stop_if_error(limg_compress(&image, &params, &compressed));

    const int block = 10;                       /* blocks of 8x8, from left to right and top to bottom */
    const int32_t *before = compressed->y_coeffs + 64 * block, *after = compressed->y_quantized + 64 * block;
    printf("coefficients                            levels\n");
    for (int row = 0; row < 8; row++) {
        for (int i = 0; i < 8; i++) printf("%5d", (int)before[8 * row + i]);
        for (int i = 0; i < 8; i++) printf("%4d", (int)after[8 * row + i]);
        printf("\n");
    }

    int32_t zigzag[64];
    limg_zigzag_scan(after, zigzag);
    printf("levels in zig-zag order:");
    for (int i = 0; i < 16; i++) printf(" %d", (int)zigzag[i]);
    printf(" ...\n");

    limg_free_compressed(compressed);
    free(pixels);
    return 0;
}
