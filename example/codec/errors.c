/* Every function tells what went wrong, and leaves nothing to release. */

#include "../common/picture.h"

#include <stdio.h>

static int full_disk(void *context, const uint8_t *data, size_t length)
{
    (void)context;
    (void)data;
    (void)length;
    return 1;
}

int main(void)
{
    uint8_t pixels[8 * 8 * 3] = {0};
    limg_image_t image = {.width = 8, .height = 8, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75};
    limg_compressed_t *compressed = NULL;

    printf("library %s\n", limg_version());
    printf("no image:       %s\n", limg_error_string(limg_compress(NULL, &params, &compressed)));

    limg_image_t wrong = image;
    wrong.width = -1;
    printf("negative width: %s\n", limg_error_string(limg_compress(&wrong, &params, &compressed)));

    params.quality = 101;
    printf("quality 101:    %s\n", limg_error_string(limg_compress(&image, &params, &compressed)));

    params.quality = 75;
    printf("full disk:      %s\n", limg_error_string(limg_jfif_encode(&image, &params, full_disk, NULL)));
    printf("nothing wrong:  %s\n", limg_error_string(limg_compress(&image, &params, &compressed)));
    limg_free_compressed(compressed);
    return 0;
}
