/* Decodes into memory of the application, such as the buffer of a display. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    static uint8_t screen[128 * 96 * 3];
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75};
    limg_compressed_t *compressed;

    stop_if_error(limg_compress(&image, &params, &compressed));
    printf("needs %zu bytes, the buffer has %zu\n", limg_decoded_size(compressed), sizeof(screen));

    limg_image_t output = {.data = screen};     /* the library fills in the size and the format */
    stop_if_error(limg_decompress_into(compressed, &output, sizeof(screen)));
    printf("%.1f dB\n", psnr(pixels, screen, sizeof(screen)));

    /* If it does not fit, nothing is written. */
    limg_error_t err = limg_decompress_into(compressed, &output, 1000);
    printf("with 1000 bytes: %s\n", limg_error_string(err));

    limg_free_compressed(compressed);
    free(pixels);
    return 0;
}
