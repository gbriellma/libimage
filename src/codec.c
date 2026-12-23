/* codec.c -- JPEG compression/decompression pipeline (int32, SCALE=2^13)
 *
 * v2: block-based pipeline, grayscale fast path, subsampling, enum validation.
 */

#include "../include/libimage.h"
#include "../include/internal.h"
#include <stdlib.h>
#include <string.h>
#ifndef ESP_PLATFORM
#include <time.h>
#endif

static void codec_profile_add(uint32_t *elapsed_us, uint32_t *calls,
                              int64_t t0, int64_t t1)
{
    uint64_t sum;

    if (!elapsed_us || !calls) return;
    if (t1 > t0) {
        sum = (uint64_t)*elapsed_us + (uint64_t)(t1 - t0);
        *elapsed_us = (sum > UINT32_MAX) ? UINT32_MAX : (uint32_t)sum;
    }
    if (*calls < UINT32_MAX) {
        (*calls)++;
    }
}

static void codec_profile_dct_call(void (*dct_func)(const int32_t*, int32_t*),
                                   const int32_t *input, int32_t *output,
                                   limg_compressed_t *profile)
{
    int64_t t0 = codec_time_us();
    dct_func(input, output);
    codec_profile_add(&profile->dct_kernel_us, &profile->dct_kernel_calls,
                      t0, codec_time_us());
}

static void codec_profile_idct_call(void (*idct_func)(const int32_t*, int32_t*),
                                    const int32_t *input, int32_t *output,
                                    limg_compressed_t *profile)
{
    int64_t t0 = codec_time_us();
    idct_func(input, output);
    codec_profile_add(&profile->idct_kernel_us, &profile->idct_kernel_calls,
                      t0, codec_time_us());
}

void (*limgi_forward_dct(limg_dct_method_t method))(const int32_t *, int32_t *)
{
    switch (method) {
        case LIMG_DCT_MATRIX:      return limgi_dct_matrix_2d;
        case LIMG_DCT_RDCT:        return limgi_dct_rdct_2d;
        case LIMG_DCT_SILVEIRA_J3: return limgi_dct_silveira_j3_2d;
        case LIMG_DCT_SILVEIRA_J7: return limgi_dct_silveira_j7_2d;
        case LIMG_DCT_IDENTITY:    return limgi_dct_identity_2d;
        default:                   return limgi_dct_loeffler_2d;
    }
}

limg_error_t limg_compress(const limg_image_t *image,
                           const limg_params_t *params,
                           limg_compressed_t **compressed)
{
    int32_t w, h, bx, by, num_luma, num_chroma;
    int is_gray, skip_q, keep_c;
    limg_subsampling_t subsamp;
    size_t luma_elems, chroma_elems, luma_bytes, chroma_bytes;

    if (!image || !params || !compressed) return LIMG_ERROR_NULL_POINTER;
    if (!image->data) return LIMG_ERROR_NULL_POINTER;
    if (image->width <= 0 || image->height <= 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_dct_method(params->dct_method)) return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_valid_colorspace(image->colorspace)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_subsampling(params->subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_quality_factor(params->quality_factor)) return LIMG_ERROR_INVALID_QUALITY;

    w = image->width;
    h = image->height;
    is_gray = (image->colorspace == LIMG_COLORSPACE_GRAYSCALE);
    skip_q  = (params->flags & LIMG_FLAG_SKIP_QUANTIZATION) ||
              (params->dct_method == LIMG_DCT_IDENTITY);
    keep_c  = (params->flags & LIMG_FLAG_KEEP_COEFFS) != 0;
    /* grayscale has no chroma; subsampling param is silently ignored → 444 */
    subsamp = is_gray ? LIMG_SUBSAMP_444 : params->subsampling;

    if (!codec_compute_block_geometry(w, h, image->colorspace, subsamp,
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
    comp->quality_factor = params->quality_factor;
    comp->dct_method     = params->dct_method;
    comp->colorspace     = image->colorspace;
    comp->subsampling    = subsamp;
    comp->flags          = params->flags & ~LIMG_FLAG_LEGACY_DECODE;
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
    int32_t quant_luma[64], quant_chroma[64];
    int class_j = limgi_method_to_class_j(params->dct_method);
    limgi_scale_quant_table(limgi_Q50_LUMA, params->quality_factor, quant_luma);
    limgi_scale_quant_table(limgi_Q50_CHROMA, params->quality_factor, quant_chroma);

    if (params->dct_method == LIMG_DCT_RDCT) {
        limgi_apply_approx_norm_correction(quant_luma);
        limgi_apply_approx_norm_correction(quant_chroma);
    } else if (class_j == 3 || class_j == 7) {
        limgi_apply_class_norm_correction(quant_luma, class_j);
        limgi_apply_class_norm_correction(quant_chroma, class_j);
    }


    void (*dct_func)(const int32_t*, int32_t*) = limgi_forward_dct(params->dct_method);

    /* Process luma blocks */
    for (int32_t j = 0; j < by; j++) {
        for (int32_t i = 0; i < bx; i++) {
            CODEC_YIELD_EVERY(j * bx + i, 64);
            int32_t block[64], dct_out[64];
            int32_t b = j * bx + i;

            if (is_gray)
                limgi_extract_luma_block_gray(image->data, w, h, i, j, block);
            else
                limgi_extract_luma_block_rgb(image->data, w, h, i, j, block);

            codec_profile_dct_call(dct_func, block, dct_out, comp);
            if (keep_c) memcpy(&comp->y_coeffs[b * 64], dct_out, 64 * sizeof(int32_t));
            if (skip_q) memcpy(&comp->y_quantized[b * 64], dct_out, 64 * sizeof(int32_t));
            else        limgi_quantize(dct_out, quant_luma, &comp->y_quantized[b * 64]);
        }
    }

    if (is_gray) return LIMG_SUCCESS;

    /* Process chroma blocks */
    if (subsamp == LIMG_SUBSAMP_444) {
        for (int32_t j = 0; j < by; j++) {
            for (int32_t i = 0; i < bx; i++) {
                CODEC_YIELD_EVERY(j * bx + i, 64);
                int32_t cb_blk[64], cr_blk[64], cb_dct[64], cr_dct[64];
                int32_t b = j * bx + i;

                limgi_extract_chroma_blocks_444(image->data, w, h, i, j, cb_blk, cr_blk);
                codec_profile_dct_call(dct_func, cb_blk, cb_dct, comp);
                codec_profile_dct_call(dct_func, cr_blk, cr_dct, comp);

                if (keep_c) {
                    memcpy(&comp->cb_coeffs[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_coeffs[b * 64], cr_dct, 64 * sizeof(int32_t));
                }
                if (skip_q) {
                    memcpy(&comp->cb_quantized[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_quantized[b * 64], cr_dct, 64 * sizeof(int32_t));
                } else {
                    limgi_quantize(cb_dct, quant_chroma, &comp->cb_quantized[b * 64]);
                    limgi_quantize(cr_dct, quant_chroma, &comp->cr_quantized[b * 64]);
                }
            }
        }
    } else if (subsamp == LIMG_SUBSAMP_420) {
        int32_t mcx = codec_ceil_div_pos(w, 16), mcy = codec_ceil_div_pos(h, 16);
        for (int32_t j = 0; j < mcy; j++) {
            for (int32_t i = 0; i < mcx; i++) {
                CODEC_YIELD_EVERY(j * mcx + i, 256);
                int32_t cb_blk[64], cr_blk[64], cb_dct[64], cr_dct[64];
                int32_t b = j * mcx + i;

                limgi_extract_chroma_blocks_420(image->data, w, h, i, j, cb_blk, cr_blk);
                codec_profile_dct_call(dct_func, cb_blk, cb_dct, comp);
                codec_profile_dct_call(dct_func, cr_blk, cr_dct, comp);

                if (keep_c) {
                    memcpy(&comp->cb_coeffs[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_coeffs[b * 64], cr_dct, 64 * sizeof(int32_t));
                }
                if (skip_q) {
                    memcpy(&comp->cb_quantized[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_quantized[b * 64], cr_dct, 64 * sizeof(int32_t));
                } else {
                    limgi_quantize(cb_dct, quant_chroma, &comp->cb_quantized[b * 64]);
                    limgi_quantize(cr_dct, quant_chroma, &comp->cr_quantized[b * 64]);
                }
            }
        }
    } else { /* 4:2:2 */
        int32_t mcx = codec_ceil_div_pos(w, 16);
        for (int32_t j = 0; j < by; j++) {
            for (int32_t i = 0; i < mcx; i++) {
                CODEC_YIELD_EVERY(j * mcx + i, 256);
                int32_t cb_blk[64], cr_blk[64], cb_dct[64], cr_dct[64];
                int32_t b = j * mcx + i;

                limgi_extract_chroma_blocks_422(image->data, w, h, i, j, cb_blk, cr_blk);
                codec_profile_dct_call(dct_func, cb_blk, cb_dct, comp);
                codec_profile_dct_call(dct_func, cr_blk, cr_dct, comp);

                if (keep_c) {
                    memcpy(&comp->cb_coeffs[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_coeffs[b * 64], cr_dct, 64 * sizeof(int32_t));
                }
                if (skip_q) {
                    memcpy(&comp->cb_quantized[b * 64], cb_dct, 64 * sizeof(int32_t));
                    memcpy(&comp->cr_quantized[b * 64], cr_dct, 64 * sizeof(int32_t));
                } else {
                    limgi_quantize(cb_dct, quant_chroma, &comp->cb_quantized[b * 64]);
                    limgi_quantize(cr_dct, quant_chroma, &comp->cr_quantized[b * 64]);
                }
            }
        }
    }

    return LIMG_SUCCESS;
}

/* Every coefficient passes through limgi_dequantize(), whose saturation protects the
 * inverse transform even when quantization is skipped. */
static void decode_block(void (*idct_func)(const int32_t*, int32_t*),
                         const int32_t *quantized, const int32_t table[64],
                         int32_t *output, limg_compressed_t *profile)
{
    int32_t coeffs[64];
    limgi_dequantize(quantized, table, coeffs);
    codec_profile_idct_call(idct_func, coeffs, output, profile);
}

static limg_error_t limg_decompress_impl(limg_compressed_t *compressed,
                                         limg_image_t *img)
{
    int32_t w, h, bx, by, expected_luma, expected_chroma;
    int is_gray, skip_q;
    limg_subsampling_t subsamp;
    limg_compressed_t *profile;
    if (!compressed || !img) return LIMG_ERROR_NULL_POINTER;
    if (!compressed->y_quantized) return LIMG_ERROR_NULL_POINTER;
    if (compressed->width <= 0 || compressed->height <= 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_dct_method(compressed->dct_method)) return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_valid_colorspace(compressed->colorspace)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_subsampling(compressed->subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_quality_factor(compressed->quality_factor)) return LIMG_ERROR_INVALID_QUALITY;

    w = compressed->width;
    h = compressed->height;
    is_gray = (compressed->colorspace == LIMG_COLORSPACE_GRAYSCALE);
    skip_q  = (compressed->flags & LIMG_FLAG_SKIP_QUANTIZATION) ||
              (compressed->dct_method == LIMG_DCT_IDENTITY);
    subsamp = compressed->subsampling;

    if (!codec_compute_block_geometry(w, h, compressed->colorspace, subsamp,
                                      &bx, &by, &expected_luma, &expected_chroma)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }
    if (compressed->num_blocks_y != expected_luma ||
            compressed->num_blocks_chroma != expected_chroma) {
        return LIMG_ERROR_INVALID_FRAME;
    }

    if (!is_gray && (!compressed->cb_quantized || !compressed->cr_quantized))
        return LIMG_ERROR_NULL_POINTER;

    if (!img->data) return LIMG_ERROR_NULL_POINTER;
    profile = compressed;
    profile->idct_kernel_us = 0u;
    profile->idct_kernel_calls = 0u;
    img->width  = w;
    img->height = h;
    img->colorspace = is_gray ? LIMG_COLORSPACE_GRAYSCALE : LIMG_COLORSPACE_RGB;

    /* Same table preparation as encode. This belongs to dequant/setup, not
     * to the arithmetic cost of the approximate inverse DCT kernel. */
    int32_t quant_luma[64], quant_chroma[64];
    int class_j = limgi_method_to_class_j(compressed->dct_method);
    limgi_scale_quant_table(limgi_Q50_LUMA, compressed->quality_factor, quant_luma);
    limgi_scale_quant_table(limgi_Q50_CHROMA, compressed->quality_factor, quant_chroma);

    if (compressed->dct_method == LIMG_DCT_RDCT) {
        limgi_apply_approx_norm_correction(quant_luma);
        limgi_apply_approx_norm_correction(quant_chroma);
    } else if (class_j == 3 || class_j == 7) {
        limgi_apply_class_norm_correction(quant_luma, class_j);
        limgi_apply_class_norm_correction(quant_chroma, class_j);
    }

    void (*idct_func)(const int32_t*, int32_t*);
    switch (compressed->dct_method) {
        case LIMG_DCT_MATRIX:      idct_func = limgi_idct_matrix_2d;       break;
        case LIMG_DCT_RDCT:        idct_func = limgi_idct_rdct_2d;         break;
        case LIMG_DCT_SILVEIRA_J3: idct_func = limgi_idct_silveira_j3_2d;  break;
        case LIMG_DCT_SILVEIRA_J7: idct_func = limgi_idct_silveira_j7_2d;  break;
        case LIMG_DCT_IDENTITY:    idct_func = limgi_idct_identity_2d;     break;
        default:                   idct_func = limgi_idct_loeffler_2d;     break;
    }

    if (compressed->flags & LIMG_FLAG_LEGACY_DECODE) {
        limgi_legacy_quant_table(limgi_Q50_LUMA, compressed->quality_factor, compressed->dct_method, quant_luma);
        limgi_legacy_quant_table(limgi_Q50_CHROMA, compressed->quality_factor, compressed->dct_method, quant_chroma);
        if (compressed->dct_method == LIMG_DCT_LOEFFLER) idct_func = limgi_idct_loeffler_legacy_2d;
        if (compressed->dct_method == LIMG_DCT_MATRIX) idct_func = limgi_idct_matrix_legacy_2d;
        if (compressed->dct_method == LIMG_DCT_RDCT) idct_func = limgi_idct_rdct_legacy_2d;
        if (compressed->dct_method == LIMG_DCT_SILVEIRA_J3) idct_func = limgi_idct_silveira_j3_legacy_2d;
        if (compressed->dct_method == LIMG_DCT_SILVEIRA_J7) idct_func = limgi_idct_silveira_j7_legacy_2d;
    }

    if (skip_q)
        for (int i = 0; i < 64; i++) quant_luma[i] = quant_chroma[i] = 1;

    if (is_gray) {
        for (int32_t j = 0; j < by; j++) {
            for (int32_t i = 0; i < bx; i++) {
                CODEC_YIELD_EVERY(j * bx + i, 256);
                int32_t b = j * bx + i;
                int32_t y_block[64];
                decode_block(idct_func, &compressed->y_quantized[b * 64], quant_luma, y_block, profile);
                limgi_write_block_to_gray(img->data, w, h, i, j, y_block);
            }
        }
        return LIMG_SUCCESS;
    }

    if (subsamp == LIMG_SUBSAMP_444) {
        for (int32_t j = 0; j < by; j++) {
            for (int32_t i = 0; i < bx; i++) {
                CODEC_YIELD_EVERY(j * bx + i, 64);
                int32_t b = j * bx + i;
                int32_t y_block[64], cb_block[64], cr_block[64];
                decode_block(idct_func, &compressed->y_quantized[b * 64], quant_luma, y_block, profile);
                decode_block(idct_func, &compressed->cb_quantized[b * 64], quant_chroma, cb_block, profile);
                decode_block(idct_func, &compressed->cr_quantized[b * 64], quant_chroma, cr_block, profile);
                limgi_write_block_to_rgb(img->data, w, h, i, j, y_block, cb_block, cr_block);
            }
        }
    } else if (subsamp == LIMG_SUBSAMP_420) {
        int32_t mcx = codec_ceil_div_pos(w, 16), mcy = codec_ceil_div_pos(h, 16);
        for (int32_t mj = 0; mj < mcy; mj++) {
            for (int32_t mi = 0; mi < mcx; mi++) {
                CODEC_YIELD_EVERY(mj * mcx + mi, 64);
                int32_t cidx = mj * mcx + mi;
                int32_t cb_raw[64], cr_raw[64];
                decode_block(idct_func, &compressed->cb_quantized[cidx * 64], quant_chroma, cb_raw, profile);
                decode_block(idct_func, &compressed->cr_quantized[cidx * 64], quant_chroma, cr_raw, profile);
                int32_t cb_tl[64], cb_tr[64], cb_bl[64], cb_br[64];
                int32_t cr_tl[64], cr_tr[64], cr_bl[64], cr_br[64];
                limgi_upsample_chroma_420(cb_raw, cb_tl, cb_tr, cb_bl, cb_br);
                limgi_upsample_chroma_420(cr_raw, cr_tl, cr_tr, cr_bl, cr_br);

                int32_t lbx = mi * 2, lby = mj * 2;
                struct { int dx, dy; int32_t *cbu, *cru; } quad[4] = {
                    {0,0,cb_tl,cr_tl},{1,0,cb_tr,cr_tr},{0,1,cb_bl,cr_bl},{1,1,cb_br,cr_br}
                };
                for (int q = 0; q < 4; q++) {
                    int32_t li = lbx + quad[q].dx, lj = lby + quad[q].dy;
                    if (li >= bx || lj >= by) continue;
                    int32_t lb = lj * bx + li;
                    int32_t y_block[64];
                    decode_block(idct_func, &compressed->y_quantized[lb * 64], quant_luma, y_block, profile);
                    limgi_write_block_to_rgb(img->data, w, h, li, lj, y_block, quad[q].cbu, quad[q].cru);
                }
            }
        }
    } else { /* 4:2:2 */
        int32_t mcx = codec_ceil_div_pos(w, 16);
        for (int32_t j = 0; j < by; j++) {
            for (int32_t mi = 0; mi < mcx; mi++) {
                CODEC_YIELD_EVERY(j * mcx + mi, 256);
                int32_t cidx = j * mcx + mi;
                int32_t cb_raw[64], cr_raw[64];
                decode_block(idct_func, &compressed->cb_quantized[cidx * 64], quant_chroma, cb_raw, profile);
                decode_block(idct_func, &compressed->cr_quantized[cidx * 64], quant_chroma, cr_raw, profile);
                int32_t cb_l[64], cb_r[64], cr_l[64], cr_r[64];
                limgi_upsample_chroma_422(cb_raw, cb_l, cb_r);
                limgi_upsample_chroma_422(cr_raw, cr_l, cr_r);

                for (int side = 0; side < 2; side++) {
                    int32_t li = mi * 2 + side;
                    if (li >= bx) continue;
                    int32_t lb = j * bx + li;
                    int32_t y_block[64];
                    decode_block(idct_func, &compressed->y_quantized[lb * 64], quant_luma, y_block, profile);
                    limgi_write_block_to_rgb(img->data, w, h, li, j, y_block,
                                       side == 0 ? cb_l : cb_r, side == 0 ? cr_l : cr_r);
                }
            }
        }
    }

    return LIMG_SUCCESS;
}

limg_error_t limg_decompress(limg_compressed_t *compressed,
                             limg_image_t **image)
{
    int is_gray;
    size_t out_bytes;
    limg_error_t err;

    if (!compressed || !image) return LIMG_ERROR_NULL_POINTER;
    if (!compressed->y_quantized) return LIMG_ERROR_NULL_POINTER;
    if (compressed->width <= 0 || compressed->height <= 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_colorspace(compressed->colorspace)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!codec_checked_mul3_size((size_t)compressed->width, (size_t)compressed->height,
                                 (size_t)((compressed->colorspace == LIMG_COLORSPACE_GRAYSCALE) ? 1 : 3),
                                 &out_bytes)) {
        return LIMG_ERROR_INVALID_DIMENSIONS;
    }

    *image = (limg_image_t*)codec_alloc_zero_small_bytes(sizeof(limg_image_t));
    if (!*image) return LIMG_ERROR_ALLOCATION_FAILED;

    is_gray = (compressed->colorspace == LIMG_COLORSPACE_GRAYSCALE);
    (*image)->width = compressed->width;
    (*image)->height = compressed->height;
    (*image)->colorspace = is_gray ? LIMG_COLORSPACE_GRAYSCALE : LIMG_COLORSPACE_RGB;
    (*image)->data = (uint8_t*)codec_alloc_zero_bytes(out_bytes);
    if (!(*image)->data) {
        CODEC_FREE(*image);
        *image = NULL;
        return LIMG_ERROR_ALLOCATION_FAILED;
    }

    err = limg_decompress_impl(compressed, *image);
    if (err != LIMG_SUCCESS) {
        limg_free_image(*image);
        *image = NULL;
    }
    return err;
}

limg_error_t limg_decompress_into(limg_compressed_t *compressed,
                                  limg_image_t *image)
{
    return limg_decompress_impl(compressed, image);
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

limg_error_t limg_decompress_timed(limg_compressed_t *compressed, limg_image_t **image,
                                   double *milliseconds)
{
    clock_t start = clock();
    limg_error_t result = limg_decompress(compressed, image);
    *milliseconds = 1000.0 * (clock() - start) / CLOCKS_PER_SEC;
    return result;
}
#endif
