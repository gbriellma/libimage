/* encode.c - Pixels to quantized coefficients, one block at a time */

#include "core/profile.h"
#ifndef ESP_PLATFORM
#include <time.h>
#endif

limg_error_t limg_compress(const limg_image_t *image,
                           const limg_params_t *params,
                           limg_compressed_t **compressed)
{
    int32_t w, h, bx, by, num_luma, num_chroma;
    int is_gray, skip_q, keep_c, count;
    limg_subsampling_t subsamp;
    limg_colorspace_t colorspace;
    limgi_source_t source;
    limgi_kernel_t dct_func;
    limg_error_t error;
    float quality;
    size_t luma_elems, chroma_elems, luma_bytes, chroma_bytes;

    if (!image || !params || !compressed) return LIMG_ERROR_NULL_POINTER;
    if (!image->data) return LIMG_ERROR_NULL_POINTER;
    if (image->width <= 0 || image->height <= 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_dct_method(params->dct_method)) return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_valid_format(image->format)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_subsampling_option(params->subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_coefficients(params->coefficients)) return LIMG_ERROR_INVALID_QUALITY;
    dct_func = limgi_forward_dct(params->dct_method);
    if (!dct_func) return LIMG_ERROR_UNSUPPORTED;
    error = limgi_read_quality(params, &quality);
    if (error != LIMG_SUCCESS) return error;

    w = image->width;
    h = image->height;
    source = (limgi_source_t){image->data, image->stride, w, h, image->format};
    if (limg_row_bytes(w, image->format) == 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (source.stride == 0) source.stride = limg_row_bytes(w, image->format);
    if (source.stride < limg_row_bytes(w, image->format)) return LIMG_ERROR_INVALID_DIMENSIONS;
    is_gray = limgi_is_gray(image->format, params->subsampling);
    count   = params->coefficients ? params->coefficients : 64;
    colorspace = is_gray ? LIMG_COLORSPACE_GRAYSCALE : LIMG_COLORSPACE_RGB;
    skip_q  = (params->flags & LIMG_FLAG_SKIP_QUANTIZATION) ||
              (params->dct_method == LIMG_DCT_IDENTITY);
    keep_c  = (params->flags & LIMG_FLAG_KEEP_COEFFS) != 0;
    /* grayscale has no chroma to subsample */
    subsamp = is_gray ? LIMG_SUBSAMP_444 : params->subsampling;

    if (!codec_compute_block_geometry(w, h, colorspace, subsamp,
                                      &bx, &by, &num_luma, &num_chroma)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }
    if (!codec_checked_mul_size((size_t)num_luma, 64u, &luma_elems)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }
    if (!codec_checked_mul_size((size_t)num_chroma, 64u, &chroma_elems)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }
    if (!codec_checked_mul_size(luma_elems, sizeof(int32_t), &luma_bytes)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }
    if (!codec_checked_mul_size(chroma_elems, sizeof(int32_t), &chroma_bytes)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }

    *compressed = (limg_compressed_t*)codec_alloc_zero_small_bytes(sizeof(limg_compressed_t));
    if (!*compressed) return LIMG_ERROR_ALLOCATION_FAILED;

    limg_compressed_t *comp = *compressed;
    comp->width          = w;
    comp->height         = h;
    comp->quality_factor = quality;
    comp->has_tables     = params->tables != NULL;
    if (params->tables) comp->tables = *params->tables;
    comp->dct_method     = params->dct_method;
    comp->colorspace     = colorspace;
    comp->subsampling    = subsamp;
    comp->flags          = params->flags & (LIMG_FLAG_SKIP_QUANTIZATION | LIMG_FLAG_KEEP_COEFFS);
    comp->num_blocks_y      = num_luma;
    comp->num_blocks_chroma = num_chroma;
    comp->dct_kernel_us = 0u;
    comp->idct_kernel_us = 0u;
    comp->dct_kernel_calls = 0u;
    comp->idct_kernel_calls = 0u;

    comp->y_quantized = (int32_t*)codec_alloc_zero_bytes(luma_bytes);
    if (!comp->y_quantized) { limg_free_compressed(comp); *compressed = NULL; return LIMG_ERROR_ALLOCATION_FAILED; }

    if (keep_c) {
        comp->y_coeffs = (int32_t*)codec_alloc_zero_bytes(luma_bytes);
        if (!comp->y_coeffs) { limg_free_compressed(comp); *compressed = NULL; return LIMG_ERROR_ALLOCATION_FAILED; }
    }

    if (!is_gray) {
        comp->cb_quantized = (int32_t*)codec_alloc_zero_bytes(chroma_bytes);
        comp->cr_quantized = (int32_t*)codec_alloc_zero_bytes(chroma_bytes);
        if (!comp->cb_quantized || !comp->cr_quantized) {
            limg_free_compressed(comp); *compressed = NULL; return LIMG_ERROR_ALLOCATION_FAILED;
        }
        if (keep_c) {
            comp->cb_coeffs = (int32_t*)codec_alloc_zero_bytes(chroma_bytes);
            comp->cr_coeffs = (int32_t*)codec_alloc_zero_bytes(chroma_bytes);
            if (!comp->cb_coeffs || !comp->cr_coeffs) {
                limg_free_compressed(comp); *compressed = NULL; return LIMG_ERROR_ALLOCATION_FAILED;
            }
        }
    }

    /* Quantization tables are prepared once per frame, before the block loop.
     * For approximate DCTs, diagonal norm factors are absorbed here so the
     * RDCT/Silveira transform kernels remain multiplier-free. */
    int32_t steps[2][64];
    limgi_kernel_steps(params->tables, quality, params->dct_method, steps);
    if (skip_q)
        for (int i = 0; i < 64; i++) steps[0][i] = steps[1][i] = 1;


    /* Process luma blocks */
    for (int32_t j = 0; j < by; j++) {
        for (int32_t i = 0; i < bx; i++) {
            CODEC_YIELD_EVERY(j * bx + i, 64);
            int32_t block[64], dct_out[64];
            int32_t b = j * bx + i;

            limgi_extract_luma(&source, i, j, block);

            codec_profile_dct_call(dct_func, block, dct_out, comp);
            if (keep_c) memcpy(&comp->y_coeffs[b * 64], dct_out, 64 * sizeof(int32_t));
            limgi_quantize(dct_out, steps[0], count, &comp->y_quantized[b * 64]);
        }
    }

    if (is_gray) return LIMG_SUCCESS;

    /* Process chroma blocks */
    int step_x = limgi_chroma_step_x(subsamp), step_y = limgi_chroma_step_y(subsamp);
    int32_t mcx = codec_ceil_div_pos(w, 8 * step_x);
    for (int32_t b = 0; b < num_chroma; b++) {
        CODEC_YIELD_EVERY(b, 64);
        int32_t samples[2][64], dct_out[64];
        int32_t *coeffs[2] = {comp->cb_coeffs, comp->cr_coeffs};
        int32_t *levels[2] = {comp->cb_quantized, comp->cr_quantized};

        limgi_extract_chroma(&source, b % mcx, b / mcx, step_x, step_y, samples[0], samples[1]);
        for (int p = 0; p < 2; p++) {
            codec_profile_dct_call(dct_func, samples[p], dct_out, comp);
            if (keep_c) memcpy(&coeffs[p][b * 64], dct_out, sizeof(dct_out));
            limgi_quantize(dct_out, steps[1], count, &levels[p][b * 64]);
        }
    }

    return LIMG_SUCCESS;
}

#ifndef ESP_PLATFORM
limg_error_t limg_compress_timed(const limg_image_t *image, const limg_params_t *params,
                                 limg_compressed_t **compressed, double *milliseconds)
{
    clock_t start = clock();
    limg_error_t result = limg_compress(image, params, compressed);
    *milliseconds = 1000.0 * (clock() - start) / CLOCKS_PER_SEC;
    return result;
}
#endif
