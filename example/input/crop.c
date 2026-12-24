/* Encodes a part of a larger image without copying it: stride is the distance between two rows. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    enum { WIDTH = 320, HEIGHT = 240, LEFT = 80, TOP = 40 };
    uint8_t *pixels = make_picture(WIDTH, HEIGHT);
    limg_image_t part = {
        .width = 160,
        .height = 160,
        .format = LIMG_FORMAT_RGB888,
        .data = pixels + 3 * (TOP * WIDTH + LEFT),  /* the first pixel of the part */
        .stride = 3 * WIDTH,                        /* the row of the whole image; 0 if there is nothing between rows */
    };
    limg_params_t params = {.quality = 75};
    size_t capacity = limg_jfif_max_size(part.width, part.height, part.format, &params), size;
    uint8_t *jpg = malloc(capacity);
    if (!jpg) return 1;
    stop_if_error(limg_jfif_encode_buffer(&part, &params, jpg, capacity, &size));
    printf("160x160 out of 320x240: %zu bytes\n", size);
    free(jpg);
    free(pixels);
    return 0;
}
