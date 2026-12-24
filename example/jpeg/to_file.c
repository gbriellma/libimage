/* Writes a .jpg that any viewer opens. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

/* Receives the file in pieces. Anything but 0 stops the encoder. */
static int to_file(void *file, const uint8_t *data, size_t length)
{
    return fwrite(data, 1, length, file) != length;
}

int main(void)
{
    uint8_t *pixels = make_picture(320, 240);
    limg_image_t image = {.width = 320, .height = 240, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75, .subsampling = LIMG_SUBSAMP_420};

    FILE *file = fopen("picture.jpg", "wb");
    if (!file) return 1;
    limg_error_t err = limg_jfif_encode(&image, &params, to_file, file);
    long size = ftell(file);
    if (fclose(file) != 0 && err == LIMG_SUCCESS) err = LIMG_ERROR_WRITE_FAILED;
    stop_if_error(err);

    printf("picture.jpg: %ld bytes, from %d\n", size, 320 * 240 * 3);
    free(pixels);
    return 0;
}
