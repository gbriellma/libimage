/* Quality from 1 to 100, the factor k that it stands for, and what each one gives. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    const int qualities[] = {10, 25, 50, 75, 90};

    printf("quality     k      dB   bytes of the .jpg\n");
    for (int i = 0; i < 5; i++) {
        limg_params_t params = {.quality = qualities[i]};   /* or .quality_factor = k */
        limg_compressed_t *compressed;
        limg_image_t *decoded;
        size_t size;
        stop_if_error(limg_compress(&image, &params, &compressed));
        stop_if_error(limg_decompress(compressed, &decoded));
        limg_jfif_encode_buffer(&image, &params, NULL, 0, &size);
        printf("%7d %5.2f %7.1f %8zu\n", qualities[i], limg_quality_to_factor(qualities[i]),
               psnr(pixels, decoded->data, 128 * 96 * 3), size);
        limg_free_image(decoded);
        limg_free_compressed(compressed);
    }
    free(pixels);
    return 0;
}
