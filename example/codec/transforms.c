/* The same picture with each transform. The last three have no multiplications. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    static const struct {
        const char *name;
        limg_dct_method_t method;
    } transforms[] = {
        {"Loeffler", LIMG_DCT_LOEFFLER},
        {"matrix", LIMG_DCT_MATRIX},
        {"RDCT", LIMG_DCT_RDCT},
        {"Silveira j=3", LIMG_DCT_SILVEIRA_J3},
        {"Silveira j=7", LIMG_DCT_SILVEIRA_J7},
    };
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};

    for (int i = 0; i < 5; i++) {
        limg_params_t params = {.quality = 75, .dct_method = transforms[i].method};
        limg_compressed_t *compressed;
        limg_image_t *decoded;
        stop_if_error(limg_compress(&image, &params, &compressed));
        stop_if_error(limg_decompress(compressed, &decoded));
        printf("%-14s %.1f dB\n", transforms[i].name, psnr(pixels, decoded->data, 128 * 96 * 3));
        limg_free_image(decoded);
        limg_free_compressed(compressed);
    }
    free(pixels);
    return 0;
}
