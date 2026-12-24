/* metrics.c - How close a decoded image is to the original */

#include "metrics.h"
#include <math.h>
#include <stdlib.h>

/* Calculate PSNR */
double calculate_psnr(const limg_image_t *orig, const limg_image_t *recon) {
    if (!orig || !recon || orig->width != recon->width || orig->height != recon->height)
        return 0.0;
    
    double mse = 0.0;
    int total = orig->width * orig->height * 3;
    
    for (int i = 0; i < total; i++) {
        double diff = (double)orig->data[i] - (double)recon->data[i];
        mse += diff * diff;
    }
    mse /= total;
    
    return (mse < 1e-10) ? 100.0 : 10.0 * log10(255.0 * 255.0 / mse);
}

/* Calculate SSIM channel */
static double calculate_ssim_channel(const uint8_t *orig, const uint8_t *recon, 
                              int width, int height, int stride) {
    const double C1 = 6.5025, C2 = 58.5225;
    const int hw = 3;
    double ssim_sum = 0.0;
    int count = 0;
    
    for (int y = hw; y < height - hw; y++) {
        for (int x = hw; x < width - hw; x++) {
            double mo = 0.0, mr = 0.0, vo = 0.0, vr = 0.0, cov = 0.0;
            int wc = 0;
            
            for (int wy = -hw; wy <= hw; wy++) {
                for (int wx = -hw; wx <= hw; wx++) {
                    int idx = ((y + wy) * width + (x + wx)) * stride;
                    mo += (double)orig[idx];
                    mr += (double)recon[idx];
                    wc++;
                }
            }
            mo /= wc; mr /= wc;
            
            for (int wy = -hw; wy <= hw; wy++) {
                for (int wx = -hw; wx <= hw; wx++) {
                    int idx = ((y + wy) * width + (x + wx)) * stride;
                    double do_ = (double)orig[idx] - mo;
                    double dr = (double)recon[idx] - mr;
                    vo += do_ * do_;
                    vr += dr * dr;
                    cov += do_ * dr;
                }
            }
            vo /= (wc - 1); vr /= (wc - 1); cov /= (wc - 1);
            
            ssim_sum += (2.0 * mo * mr + C1) * (2.0 * cov + C2) /
                       ((mo*mo + mr*mr + C1) * (vo + vr + C2));
            count++;
        }
    }
    return count > 0 ? ssim_sum / count : 1.0;
}

/* Calculate SSIM */
double calculate_ssim(const limg_image_t *orig, const limg_image_t *recon) {
    if (!orig || !recon || orig->width != recon->width || orig->height != recon->height)
        return 0.0;
    
    double ssim_r = calculate_ssim_channel(orig->data + 0, recon->data + 0, 
                                          orig->width, orig->height, 3);
    double ssim_g = calculate_ssim_channel(orig->data + 1, recon->data + 1, 
                                          orig->width, orig->height, 3);
    double ssim_b = calculate_ssim_channel(orig->data + 2, recon->data + 2, 
                                          orig->width, orig->height, 3);
    
    return (ssim_r + ssim_g + ssim_b) / 3.0;
}
