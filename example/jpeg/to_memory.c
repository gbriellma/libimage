/* Writes a .jpg into a buffer, for a radio, a socket, or a database. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint8_t *pixels = make_picture(320, 240);
    limg_image_t image = {.width = 320, .height = 240, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75, .subsampling = LIMG_SUBSAMP_420};

    /* Without a buffer it only measures the file. That takes as long as encoding it. */
    size_t size;
    limg_error_t err = limg_jfif_encode_buffer(&image, &params, NULL, 0, &size);
    if (err != LIMG_ERROR_BUFFER_TOO_SMALL) stop_if_error(err);

    uint8_t *jpg = malloc(size);
    if (!jpg) return 1;
    stop_if_error(limg_jfif_encode_buffer(&image, &params, jpg, size, &size));
    printf("%zu bytes in memory, starting with %02X %02X\n", size, jpg[0], jpg[1]);

    /* The other way: a buffer that is always enough, with a single pass. */
    printf("no file of this size exceeds %zu bytes\n", limg_jfif_max_size(320, 240, LIMG_FORMAT_RGB888, &params));
    free(jpg);
    free(pixels);
    return 0;
}
