/* The formats of cameras go straight to the encoder, without a conversion before. */

#include "../common/picture.h"

#include <stdio.h>

enum { WIDTH = 64, HEIGHT = 48 };

static void show(const char *name, limg_format_t format, uint8_t *pixels)
{
    limg_image_t image = {.width = WIDTH, .height = HEIGHT, .format = format, .data = pixels};
    limg_params_t params = {.quality = 75, .subsampling = LIMG_SUBSAMP_422};
    static uint8_t jpg[16384];
    size_t size;
    stop_if_error(limg_jfif_encode_buffer(&image, &params, jpg, sizeof(jpg), &size));
    printf("%-10s %3zu bytes per row, .jpg of %zu bytes\n", name, limg_row_bytes(WIDTH, format), size);
}

int main(void)
{
    static uint8_t gray[WIDTH * HEIGHT], rgb565[WIDTH * HEIGHT * 2], yuyv[WIDTH * HEIGHT * 2];
    for (int i = 0; i < WIDTH * HEIGHT; i++) {
        int x = i % WIDTH, y = i / WIDTH;
        gray[i] = (uint8_t)(4 * x);

        int r = x / 2, g = y, b = 31 - x / 2;                       /* 5, 6 and 5 bits */
        int pixel = r << 11 | g << 5 | b;
        rgb565[2 * i] = (uint8_t)(pixel >> 8);                      /* high byte first, as in the ESP32 cameras */
        rgb565[2 * i + 1] = (uint8_t)pixel;

        yuyv[2 * i] = (uint8_t)(4 * x);                             /* Y in every pixel */
        yuyv[2 * i + 1] = (uint8_t)(x % 2 ? 170 : 5 * y);           /* Cb and Cr by turns */
    }
    show("GRAY8", LIMG_FORMAT_GRAY8, gray);
    show("RGB565_BE", LIMG_FORMAT_RGB565_BE, rgb565);
    show("YUYV", LIMG_FORMAT_YUYV, yuyv);
    return 0;
}
