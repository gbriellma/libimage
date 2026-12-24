/**
 * @file process_images.c
 * @brief Process BMP images with JPEG Codec Library
 */

#include "libimage.h"
#include "bmp.h"
#include "metrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <sys/stat.h>

/* Bits per pixel of the library's own payload */
double calculate_bitrate(const limg_compressed_t *comp) {
    if (!comp) return NAN;
    size_t capacity = 191u * ((size_t)comp->num_blocks_y + 2u * comp->num_blocks_chroma);
    if (capacity > INT32_MAX) return NAN;
    uint8_t *payload = malloc(capacity);
    if (!payload) return NAN;
    int32_t bytes = limg_frame_payload_encode(comp, 0, payload, (int32_t)capacity);
    free(payload);
    return bytes < 0 ? NAN : (8.0 * bytes) / ((double)comp->width * comp->height);
}


/* Image result structure */
typedef struct {
    char filename[256];
    int width, height;
    double psnr, ssim, bitrate;
} ImageResult;

/* Process one image */
void process_image(const char *path, const char *outdir, float k,
                   limg_dct_method_t method, ImageResult *result) {
    const char *basename = strrchr(path, '/');
    basename = basename ? basename + 1 : path;
    
    printf("\n┌─────────────────────────────────────────────────────────┐\n");
    printf("│ Processing: %-43s │\n", basename);
    printf("└─────────────────────────────────────────────────────────┘\n");
    
    if (result) {
        strncpy(result->filename, basename, sizeof(result->filename) - 1);
        result->filename[sizeof(result->filename) - 1] = '\0';
    }
    
    printf("  [1/5] Loading BMP...\n");
    limg_image_t *orig = load_bmp(path);
    if (!orig) {
        printf("  ✗ Failed\n");
        if (result) result->psnr = result->ssim = result->bitrate = -1.0;
        return;
    }
    printf("  ✓ %dx%d (%d bytes)\n", orig->width, orig->height, 
           orig->width * orig->height * 3);
    
    if (result) {
        result->width = orig->width;
        result->height = orig->height;
    }
    
    printf("\n  [2/5] Compressing (k=%.1f)...\n", k);
    limg_params_t params = {0};
    params.quality_factor = k;
    params.dct_method = method;
    params.subsampling = LIMG_SUBSAMP_444;
    params.flags = (method == LIMG_DCT_IDENTITY) ? LIMG_FLAG_SKIP_QUANTIZATION : 0;
    
    limg_compressed_t *comp = NULL;
    limg_error_t err = limg_compress(orig, &params, &comp);
    
    if (err != LIMG_SUCCESS) {
        printf("  ✗ %s\n", limg_error_string(err));
        limg_free_image(orig);
        return;
    }
    printf("  ✓ Success (%d blocks)\n", comp->num_blocks_y);
    
    printf("\n  [3/5] Decompressing...\n");
    limg_image_t *recon = NULL;
    err = limg_decompress(comp, &recon);
    
    if (err != LIMG_SUCCESS) {
        printf("  ✗ %s\n", limg_error_string(err));
        limg_free_compressed(comp);
        limg_free_image(orig);
        return;
    }
    printf("  ✓ Success\n");
    
    printf("\n  [4/5] Calculating metrics...\n");
    double psnr = calculate_psnr(orig, recon);
    double ssim = calculate_ssim(orig, recon);
    double bitrate = calculate_bitrate(comp);
    
    if (result) {
        result->psnr = psnr;
        result->ssim = ssim;
        result->bitrate = bitrate;
    }
    
    printf("  ✓ PSNR: %.2f dB %s\n", psnr, 
           psnr > 40 ? "(Excellent)" : psnr > 30 ? "(Good)" : psnr > 20 ? "(Fair)" : "(Poor)");
    printf("  ✓ SSIM: %.4f\n", ssim);
    printf("  ✓ Bitrate: %.3f bpp\n", bitrate);
    
    printf("\n  [5/5] Saving...\n");
    char outfile[512];
    snprintf(outfile, sizeof(outfile), "%s/%s_k%.9g.bmp", outdir, basename, k);
    
    if (save_bmp(outfile, recon) == 0) {
        printf("  ✓ %s\n", outfile);
    } else {
        printf("  ✗ Failed to save\n");
    }
    
    printf("\n  Summary: %dx%d | k=%.1f | PSNR=%.2f dB | SSIM=%.4f | %.3f bpp\n",
           orig->width, orig->height, k, psnr, ssim, bitrate);
    
    limg_free_image(orig);
    limg_free_image(recon);
    limg_free_compressed(comp);
}

/* Process batch */
void process_batch(char *const images[], int n, float k, 
                   limg_dct_method_t method, const char *name) {
    char outdir[256];
    const char *method_str[] = {
        "loeffler", "matrix", "rdct", "silveira_j3", "silveira_j7", "identity"
    };
    snprintf(outdir, sizeof(outdir), "example/output_%s_k%.9g", method_str[method], k);
    
    printf("\n╔═══════════════════════════════════════════════════════════╗\n");
    printf("║  Processing: %-44s ║\n", name);
    printf("╚═══════════════════════════════════════════════════════════╝\n");
    
    if (mkdir(outdir, 0755) != 0 && errno != EEXIST) {
        perror(outdir);
        return;
    }
    
    printf("Output: %s/\n", outdir);
    printf("Images: %d\n", n);
    
    ImageResult *results = malloc(n * sizeof(ImageResult));
    if (!results) {
        fprintf(stderr, "ERROR: Memory allocation failed\n");
        return;
    }
    
    for (int i = 0; i < n; i++) {
        process_image(images[i], outdir, k, method, &results[i]);
    }
    
    char resfile[300];
    snprintf(resfile, sizeof(resfile), "%s/results.txt", outdir);
    FILE *f = fopen(resfile, "w");
    if (f) {
        fprintf(f, "═══════════════════════════════════════════════════════════════════════════════════\n");
        fprintf(f, "   JPEG Codec Library - Results\n");
        fprintf(f, "═══════════════════════════════════════════════════════════════════════════════════\n");
        fprintf(f, "Version: %s\n", limg_version());
        fprintf(f, "Method: %s\n", name);
        fprintf(f, "Quality: %.1f (1.0=high, 8.0=low)\n\n", k);
        fprintf(f, "%-35s %10s %10s %12s %10s %12s\n", 
               "Image", "Width", "Height", "PSNR (dB)", "SSIM", "Bitrate (bpp)");
        fprintf(f, "───────────────────────────────────────────────────────────────────────────────────\n");
        
        for (int i = 0; i < n; i++) {
            if (results[i].psnr >= 0) {
                fprintf(f, "%-35s %10d %10d %12.2f %10.4f %12.3f\n", 
                       results[i].filename, results[i].width, results[i].height,
                       results[i].psnr, results[i].ssim, results[i].bitrate);
            }
        }
        
        fprintf(f, "═══════════════════════════════════════════════════════════════════════════════════\n");
        fclose(f);
        printf("\n✓ Results: %s\n", resfile);
    }
    
    free(results);
}

int main(int argc, char **argv) {
    printf("═══════════════════════════════════════════════════════════\n");
    printf("   JPEG Codec Library - Image Processing\n");
    printf("═══════════════════════════════════════════════════════════\n");
    printf("Version: %s\n\n", limg_version());
    
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <k> <image.bmp> [image.bmp ...]\n", argv[0]);
        return 1;
    }
    char *end;
    float k = strtof(argv[1], &end);
    if (*end != '\0' || !(k > 0.0f && k <= 32.0f)) {
        fprintf(stderr, "k must be greater than 0 and at most 32\n");
        return 1;
    }
    printf("Quality: %.1f (1.0=high, 8.0=low)\n\n", k);
    
    char **images = argv + 2;
    int n = argc - 2;

    /* Process with all methods */
    process_batch(images, n, k, LIMG_DCT_LOEFFLER, "Loeffler (11 mults)");
    process_batch(images, n, k, LIMG_DCT_MATRIX, "Matrix (64 mults)");
    process_batch(images, n, k, LIMG_DCT_RDCT, "RDCT (Cintra-Bayer, 2011)");
    process_batch(images, n, k, LIMG_DCT_SILVEIRA_J3, "Silveira j=3 (2022)");
    process_batch(images, n, k, LIMG_DCT_SILVEIRA_J7, "Silveira j=7 (2022)");
    process_batch(images, n, 1.0, LIMG_DCT_IDENTITY, "Identity (validation)");
    
    printf("\n═══════════════════════════════════════════════════════════\n");
    printf("   Processing Complete!\n");
    printf("═══════════════════════════════════════════════════════════\n");
    printf("\n✓ example/output_loeffler_k%.9g/\n", k);
    printf("✓ example/output_matrix_k%.9g/\n", k);
    printf("✓ example/output_rdct_k%.9g/\n", k);
    printf("✓ example/output_silveira_j3_k%.9g/\n", k);
    printf("✓ example/output_silveira_j7_k%.9g/\n", k);
    printf("✓ example/output_identity_k1/\n\n");
    
    printf("  1.0 = High quality\n");
    printf("  2.0 = Medium (default)\n");
    printf("  4.0 = Low quality\n");
    printf("  8.0 = Very low quality\n\n");
    
    return 0;
}
