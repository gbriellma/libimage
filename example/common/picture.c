/* picture.c - See picture.h */

#include "picture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

uint8_t *make_picture(int width, int height)
{
    uint8_t *pixels = malloc((size_t)width * height * 3);
    if (!pixels) exit(1);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint8_t *p = pixels + 3 * ((size_t)y * width + x);
            int dx = x - width / 2, dy = y - height / 2, radius = height / 3;
            int inside = dx * dx + dy * dy < radius * radius;
            p[0] = (uint8_t)(inside ? 220 : 255 * x / width);
            p[1] = (uint8_t)(inside ? 90 + 60 * (x / 4 % 2) : 255 * y / height);
            p[2] = (uint8_t)(inside ? 40 : 160);
        }
    }
    return pixels;
}

void make_frame(int k, uint8_t *pixels, int width, int height)
{
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int left = (10 + 2 * k) % (width - width / 4), top = height / 3;
            int inside = x >= left && x < left + width / 4 && y >= top && y < top + height / 4;
            pixels[(size_t)y * width + x] = (uint8_t)(inside ? 230 : 60 + 60 * x / width + 40 * (y / 16 % 2));
        }
    }
}

double psnr(const uint8_t *a, const uint8_t *b, size_t length)
{
    double sum = 0;
    for (size_t i = 0; i < length; i++) sum += (a[i] - b[i]) * (a[i] - b[i]);
    return sum > 0 ? 10 * log10(255.0 * 255.0 * (double)length / sum) : 99;
}

void stop_if_error(limg_error_t err)
{
    if (err == LIMG_SUCCESS) return;
    fprintf(stderr, "%s\n", limg_error_string(err));
    exit(1);
}
