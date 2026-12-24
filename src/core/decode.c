/* decode.c - Quantized coefficients to pixels */

#include "core/profile.h"
#ifndef ESP_PLATFORM
#include <time.h>
#endif

/* Every coefficient passes through limgi_dequantize(), whose saturation protects the
 * inverse transform even when quantization is skipped. */
static void decode_block(limgi_kernel_t idct_func,
                         const int32_t *quantized, const int32_t table[64],
                         int32_t *output, limg_compressed_t *profile)
{
    int32_t coeffs[64];
    limgi_dequantize(quantized, table, coeffs);
    codec_profile_idct_call(idct_func, coeffs, output, profile);
}

size_t limg_decoded_size(const limg_compressed_t *compressed)
{
    size_t row, total;
    if (!compressed || compressed->height <= 0) return 0;
    if (!limgi_valid_colorspace(compressed->colorspace)) return 0;
    row = limg_row_bytes(compressed->width, compressed->colorspace == LIMG_COLORSPACE_GRAYSCALE
                                                ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888);
    return codec_checked_mul_size(row, (size_t)compressed->height, &total) ? total : 0;
}

limg_error_t limg_decompress_into(limg_compressed_t *compressed,
                                  limg_image_t *img, size_t capacity)
{
    int32_t w, h, bx, by, expected_luma, expected_chroma;
    int is_gray, skip_q, legacy;
    limgi_kernel_t idct_func;
    size_t stride, row_bytes;
    limg_format_t format;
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

    legacy = (compressed->flags & LIMG_FLAG_LEGACY_DECODE) != 0;
    idct_func = limgi_inverse_dct(compressed->dct_method, legacy);
    if (!idct_func) return LIMG_ERROR_UNSUPPORTED;

    if (!img->data) return LIMG_ERROR_NULL_POINTER;
    format = is_gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888;
    row_bytes = limg_row_bytes(w, format);
    stride = img->stride ? img->stride : row_bytes;
    if (row_bytes == 0 || stride < row_bytes) return LIMG_ERROR_INVALID_DIMENSIONS;
    /* The last row does not need its padding. */
    if (capacity < row_bytes || (capacity - row_bytes) / stride < (size_t)(h - 1))
        return LIMG_ERROR_BUFFER_TOO_SMALL;
    profile = compressed;
    profile->idct_kernel_us = 0u;
    profile->idct_kernel_calls = 0u;
    img->width  = w;
    img->height = h;
    img->format = format;

    /* Same table preparation as encode. This belongs to dequant/setup, not
     * to the arithmetic cost of the approximate inverse DCT kernel. */
    const limg_quant_tables_t *tables = compressed->has_tables ? &compressed->tables : NULL;
    int32_t steps[2][64];
    limgi_kernel_steps(tables, compressed->quality_factor, compressed->dct_method, steps);

    if (LIMG_ENABLE_LEGACY && legacy) {
        int32_t base[2][64];
        limgi_base_steps(tables, base);
        for (int t = 0; t < 2; t++)
            limgi_legacy_quant_table(base[t], compressed->quality_factor, compressed->dct_method, steps[t]);
    }

    if (skip_q)
        for (int i = 0; i < 64; i++) steps[0][i] = steps[1][i] = 1;

    if (is_gray) {
        for (int32_t j = 0; j < by; j++) {
            for (int32_t i = 0; i < bx; i++) {
                CODEC_YIELD_EVERY(j * bx + i, 256);
                int32_t b = j * bx + i;
                int32_t y_block[64];
                decode_block(idct_func, &compressed->y_quantized[b * 64], steps[0], y_block, profile);
                limgi_write_block_to_gray(img->data, stride, w, h, i, j, y_block);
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
                decode_block(idct_func, &compressed->y_quantized[b * 64], steps[0], y_block, profile);
                decode_block(idct_func, &compressed->cb_quantized[b * 64], steps[1], cb_block, profile);
                decode_block(idct_func, &compressed->cr_quantized[b * 64], steps[1], cr_block, profile);
                limgi_write_block_to_rgb(img->data, stride, w, h, i, j, y_block, cb_block, cr_block);
            }
        }
    } else if (subsamp == LIMG_SUBSAMP_420) {
        int32_t mcx = codec_ceil_div_pos(w, 16), mcy = codec_ceil_div_pos(h, 16);
        for (int32_t mj = 0; mj < mcy; mj++) {
            for (int32_t mi = 0; mi < mcx; mi++) {
                CODEC_YIELD_EVERY(mj * mcx + mi, 64);
                int32_t cidx = mj * mcx + mi;
                int32_t cb_raw[64], cr_raw[64];
                decode_block(idct_func, &compressed->cb_quantized[cidx * 64], steps[1], cb_raw, profile);
                decode_block(idct_func, &compressed->cr_quantized[cidx * 64], steps[1], cr_raw, profile);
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
                    decode_block(idct_func, &compressed->y_quantized[lb * 64], steps[0], y_block, profile);
                    limgi_write_block_to_rgb(img->data, stride, w, h, li, lj, y_block, quad[q].cbu, quad[q].cru);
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
                decode_block(idct_func, &compressed->cb_quantized[cidx * 64], steps[1], cb_raw, profile);
                decode_block(idct_func, &compressed->cr_quantized[cidx * 64], steps[1], cr_raw, profile);
                int32_t cb_l[64], cb_r[64], cr_l[64], cr_r[64];
                limgi_upsample_chroma_422(cb_raw, cb_l, cb_r);
                limgi_upsample_chroma_422(cr_raw, cr_l, cr_r);

                for (int side = 0; side < 2; side++) {
                    int32_t li = mi * 2 + side;
                    if (li >= bx) continue;
                    int32_t lb = j * bx + li;
                    int32_t y_block[64];
                    decode_block(idct_func, &compressed->y_quantized[lb * 64], steps[0], y_block, profile);
                    limgi_write_block_to_rgb(img->data, stride, w, h, li, j, y_block,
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
    size_t out_bytes;
    limg_error_t err;

    if (!compressed || !image) return LIMG_ERROR_NULL_POINTER;
    if (!compressed->y_quantized) return LIMG_ERROR_NULL_POINTER;
    if (compressed->width <= 0 || compressed->height <= 0) return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_colorspace(compressed->colorspace)) return LIMG_ERROR_INVALID_COLORSPACE;
    out_bytes = limg_decoded_size(compressed);
    if (out_bytes == 0) return LIMG_ERROR_INVALID_DIMENSIONS;

    *image = (limg_image_t*)codec_alloc_zero_small_bytes(sizeof(limg_image_t));
    if (!*image) return LIMG_ERROR_ALLOCATION_FAILED;

    (*image)->data = (uint8_t*)codec_alloc_zero_bytes(out_bytes);
    if (!(*image)->data) {
        CODEC_FREE(*image);
        *image = NULL;
        return LIMG_ERROR_ALLOCATION_FAILED;
    }

    err = limg_decompress_into(compressed, *image, out_bytes);
    if (err != LIMG_SUCCESS) {
        limg_free_image(*image);
        *image = NULL;
    }
    return err;
}

#ifndef ESP_PLATFORM
limg_error_t limg_decompress_timed(limg_compressed_t *compressed, limg_image_t **image,
                                   double *milliseconds)
{
    clock_t start = clock();
    limg_error_t result = limg_decompress(compressed, image);
    *milliseconds = 1000.0 * (clock() - start) / CLOCKS_PER_SEC;
    return result;
}
#endif
