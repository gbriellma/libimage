/* bmp.h - Reads and writes 24-bit BMP files */

#ifndef BMP_H
#define BMP_H

#include "libimage.h"

/* NULL on error. Release it with limg_free_image(). */
limg_image_t *load_bmp(const char *filename);

/* Returns 0 on success. */
int save_bmp(const char *filename, const limg_image_t *image);

#endif /* BMP_H */
