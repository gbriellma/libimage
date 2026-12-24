/* picture.h - What the examples need besides the library: a picture, and how close another one is to it */

#ifndef PICTURE_H
#define PICTURE_H

#include "libimage.h"

/* Color picture, 3 bytes per pixel. Release it with free(). */
uint8_t *make_picture(int width, int height);

/* Gray frame number k of a video in which a square moves. */
void make_frame(int k, uint8_t *pixels, int width, int height);

/* In dB; 99 if they are equal. */
double psnr(const uint8_t *a, const uint8_t *b, size_t length);

/* Prints the error and ends the program, unless err is LIMG_SUCCESS. */
void stop_if_error(limg_error_t err);

#endif /* PICTURE_H */
