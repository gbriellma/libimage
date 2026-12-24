/* Size of the same picture with each option that makes the file smaller. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

static void show(const char *name, const limg_image_t *image, limg_params_t params)
{
    size_t size;
    limg_error_t err = limg_jfif_encode_buffer(image, &params, NULL, 0, &size);
    if (err != LIMG_ERROR_BUFFER_TOO_SMALL) stop_if_error(err);
    printf("%-34s %6zu bytes\n", name, size);
}

int main(void)
{
    uint8_t *pixels = make_picture(320, 240);
    limg_image_t image = {.width = 320, .height = 240, .format = LIMG_FORMAT_RGB888, .data = pixels};

    show("quality 75", &image, (limg_params_t){.quality = 75});
    show("less color (4:2:0)", &image, (limg_params_t){.quality = 75, .subsampling = LIMG_SUBSAMP_420});
    show("no color", &image, (limg_params_t){.quality = 75, .subsampling = LIMG_SUBSAMP_400});
    show("15 of the 64 coefficients", &image, (limg_params_t){.quality = 75, .coefficients = 15});
    show("best Huffman tables", &image, (limg_params_t){.quality = 75, .flags = LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN});
    show("no JFIF segment", &image, (limg_params_t){.quality = 75, .flags = LIMG_FLAG_JPG_OMIT_APP0});
    show("quality 40", &image, (limg_params_t){.quality = 40});
    free(pixels);
    return 0;
}
