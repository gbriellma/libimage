/* Image to coefficients and back. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75};
    limg_compressed_t *compressed;
    limg_image_t *decoded;

    stop_if_error(limg_compress(&image, &params, &compressed));
    stop_if_error(limg_decompress(compressed, &decoded));
    printf("%dx%d, %.1f dB, %.0f%% of the levels of Y are zero\n", (int)decoded->width, (int)decoded->height,
           psnr(pixels, decoded->data, 128 * 96 * 3),
           limg_count_zeros_pct(compressed->y_quantized, compressed->num_blocks_y));

    limg_free_image(decoded);
    limg_free_compressed(compressed);
    free(pixels);
    return 0;
}
