/* metrics.h - How close a decoded image is to the original */

#ifndef METRICS_H
#define METRICS_H

#include "libimage.h"

/* In dB, or 100 for equal images. */
double calculate_psnr(const limg_image_t *orig, const limg_image_t *recon);

/* Mean of the channels. */
double calculate_ssim(const limg_image_t *orig, const limg_image_t *recon);

#endif /* METRICS_H */
