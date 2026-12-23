/* utils.c - Conversion between pixels and 8x8 blocks, one block at a time */

#include "../include/internal.h"

/* BT.601 fixed-point coefficients (shift 8) - same as colorspace.c */
#define YR  77
#define YG 150
#define YB  29
#define CBR (-43)
#define CBG (-85)
#define CBB 128
#define CRR 128
#define CRG (-107)
#define CRB (-21)

/* Partial blocks are completed by replicating the last column and line, as
 * ITU-T T.81 section A.2.4 recommends: a constant border would add an
 * artificial edge, and therefore high frequencies, to the block. */
static inline int32_t clamp_index(int32_t i, int32_t size)
{
    return i < size ? i : size - 1;
}

size_t limg_row_bytes(int32_t width, limg_format_t format)
{
    size_t bytes = 0;
    if (width <= 0 || !limgi_valid_format(format)) return 0;
    if (format == LIMG_FORMAT_RGB888) return codec_checked_mul_size((size_t)width, 3, &bytes) ? bytes : 0;
    if (format == LIMG_FORMAT_GRAY8) return (size_t)width;
    if (format == LIMG_FORMAT_YUYV || format == LIMG_FORMAT_UYVY) width = width / 2 + width % 2;
    else return codec_checked_mul_size((size_t)width, 2, &bytes) ? bytes : 0;
    return codec_checked_mul_size((size_t)width, 4, &bytes) ? bytes : 0;
}

/* The format is a constant wherever these are inlined, so each block kernel is
 * compiled for one format and tests nothing per pixel. */
#define PIXEL_INLINE static inline __attribute__((always_inline))

PIXEL_INLINE size_t pixel_offset(int32_t x, limg_format_t format)
{
    return (size_t)x * (format == LIMG_FORMAT_RGB888 ? 3 : format == LIMG_FORMAT_GRAY8 ? 1 : 2);
}

PIXEL_INLINE void read_rgb(const uint8_t *p, limg_format_t format, int32_t *r, int32_t *g, int32_t *b)
{
    if (format == LIMG_FORMAT_RGB888) {
        *r = p[0]; *g = p[1]; *b = p[2];
    } else {
        uint32_t v = format == LIMG_FORMAT_RGB565 ? (uint32_t)p[1] << 8 | p[0]
                                                  : (uint32_t)p[0] << 8 | p[1];
        uint32_t r5 = v >> 11, g6 = v >> 5 & 63u, b5 = v & 31u;
        *r = (int32_t)(r5 << 3 | r5 >> 2);
        *g = (int32_t)(g6 << 2 | g6 >> 4);
        *b = (int32_t)(b5 << 3 | b5 >> 2);
    }
}

PIXEL_INLINE void luma_block(const limgi_source_t *src, limg_format_t format,
                             int32_t bx, int32_t by, int32_t block[64])
{
    size_t col[8];
    for (int c = 0; c < 8; c++) col[c] = pixel_offset(clamp_index(bx * 8 + c, src->width), format);

    for (int r = 0; r < 8; r++) {
        const uint8_t *row = src->data + (size_t)clamp_index(by * 8 + r, src->height) * src->stride;
        for (int c = 0; c < 8; c++) {
            const uint8_t *p = row + col[c];
            int32_t y, red, green, blue;
            if (format == LIMG_FORMAT_GRAY8 || format == LIMG_FORMAT_YUYV) y = p[0];
            else if (format == LIMG_FORMAT_UYVY) y = p[1];
            else {
                read_rgb(p, format, &red, &green, &blue);
                y = (YR * red + YG * green + YB * blue + 128) >> 8;
            }
            block[r * 8 + c] = y - 128;
        }
    }
}

void limgi_extract_luma(const limgi_source_t *src, int32_t bx, int32_t by, int32_t block[64])
{
    switch (src->format) {
        case LIMG_FORMAT_GRAY8:     luma_block(src, LIMG_FORMAT_GRAY8, bx, by, block);     break;
        case LIMG_FORMAT_RGB565:    luma_block(src, LIMG_FORMAT_RGB565, bx, by, block);    break;
        case LIMG_FORMAT_RGB565_BE: luma_block(src, LIMG_FORMAT_RGB565_BE, bx, by, block); break;
        case LIMG_FORMAT_YUYV:      luma_block(src, LIMG_FORMAT_YUYV, bx, by, block);      break;
        case LIMG_FORMAT_UYVY:      luma_block(src, LIMG_FORMAT_UYVY, bx, by, block);      break;
        default:                    luma_block(src, LIMG_FORMAT_RGB888, bx, by, block);    break;
    }
}

PIXEL_INLINE void chroma_block(const limgi_source_t *src, limg_format_t format,
                               int32_t mcx, int32_t mcy, int step_x, int step_y,
                               int32_t cb_block[64], int32_t cr_block[64])
{
    int yuv = format == LIMG_FORMAT_YUYV || format == LIMG_FORMAT_UYVY;
    size_t col[16];
    for (int i = 0; i < 8 * step_x; i++) {
        int32_t x = clamp_index(mcx * 8 * step_x + i, src->width);
        col[i] = pixel_offset(yuv ? x & ~1 : x, format);    /* a YUV pair shares its chroma */
    }

    for (int r = 0; r < 8; r++) {
        int32_t cb_sum[8] = {0}, cr_sum[8] = {0};

        for (int dy = 0; dy < step_y; dy++) {
            const uint8_t *row = src->data +
                (size_t)clamp_index((mcy * 8 + r) * step_y + dy, src->height) * src->stride;
            for (int i = 0; i < 8 * step_x; i++) {
                const uint8_t *p = row + col[i];
                if (yuv) {
                    int first = format == LIMG_FORMAT_YUYV;
                    cb_sum[i / step_x] += p[first] - 128;
                    cr_sum[i / step_x] += p[first + 2] - 128;
                } else {
                    int32_t red, green, blue;
                    read_rgb(p, format, &red, &green, &blue);
                    cb_sum[i / step_x] += clamp_chroma((CBR * red + CBG * green + CBB * blue + 128) >> 8);
                    cr_sum[i / step_x] += clamp_chroma((CRR * red + CRG * green + CRB * blue + 128) >> 8);
                }
            }
        }

        for (int c = 0; c < 8; c++) {
            cb_block[r * 8 + c] = codec_div_round_symm(cb_sum[c], step_x * step_y);
            cr_block[r * 8 + c] = codec_div_round_symm(cr_sum[c], step_x * step_y);
        }
    }
}

void limgi_extract_chroma(const limgi_source_t *src, int32_t mcx, int32_t mcy,
                          int step_x, int step_y, int32_t cb_block[64], int32_t cr_block[64])
{
    /* RGB888 also gets one kernel per subsampling; the others share theirs. */
    switch (src->format) {
        case LIMG_FORMAT_RGB565:
            chroma_block(src, LIMG_FORMAT_RGB565, mcx, mcy, step_x, step_y, cb_block, cr_block); break;
        case LIMG_FORMAT_RGB565_BE:
            chroma_block(src, LIMG_FORMAT_RGB565_BE, mcx, mcy, step_x, step_y, cb_block, cr_block); break;
        case LIMG_FORMAT_YUYV:
            chroma_block(src, LIMG_FORMAT_YUYV, mcx, mcy, step_x, step_y, cb_block, cr_block); break;
        case LIMG_FORMAT_UYVY:
            chroma_block(src, LIMG_FORMAT_UYVY, mcx, mcy, step_x, step_y, cb_block, cr_block); break;
        default:
            if (step_y == 2) chroma_block(src, LIMG_FORMAT_RGB888, mcx, mcy, 2, 2, cb_block, cr_block);
            else if (step_x == 2) chroma_block(src, LIMG_FORMAT_RGB888, mcx, mcy, 2, 1, cb_block, cr_block);
            else chroma_block(src, LIMG_FORMAT_RGB888, mcx, mcy, 1, 1, cb_block, cr_block);
    }
}

/* ================================================================
 *  Block write-back to image
 * ================================================================ */

/* BT.601 inverse coefficients (shift 8) - same as colorspace.c */
#define INV_CR_R 359
#define INV_CB_G  88
#define INV_CR_G 183
#define INV_CB_B 454

void limgi_write_block_to_rgb(uint8_t *rgb, size_t stride, int32_t width, int32_t height,
                        int32_t bx, int32_t by,
                        const int32_t y_block[64],
                        const int32_t cb_block[64],
                        const int32_t cr_block[64])
{
    int32_t x0 = bx * 8, y0 = by * 8;
    for (int r = 0; r < 8; r++) {
        int32_t y = y0 + r;
        if (y >= height) break;
        for (int c = 0; c < 8; c++) {
            int32_t x = x0 + c;
            if (x >= width) break;

            int32_t yv  = y_block[r * 8 + c] + 128;
            int32_t cbv = cb_block[r * 8 + c];
            int32_t crv = cr_block[r * 8 + c];

            int32_t rv = yv + ((INV_CR_R * crv + 128) >> 8);
            int32_t gv = yv - ((INV_CB_G * cbv + INV_CR_G * crv + 128) >> 8);
            int32_t bv = yv + ((INV_CB_B * cbv + 128) >> 8);

            uint8_t *out = rgb + (size_t)y * stride + (size_t)x * 3;
            out[0] = clamp_uint8(rv);
            out[1] = clamp_uint8(gv);
            out[2] = clamp_uint8(bv);
        }
    }
}

void limgi_write_block_to_gray(uint8_t *gray, size_t stride, int32_t width, int32_t height,
                         int32_t bx, int32_t by,
                         const int32_t y_block[64])
{
    int32_t x0 = bx * 8, y0 = by * 8;
    for (int r = 0; r < 8; r++) {
        int32_t y = y0 + r;
        if (y >= height) break;
        for (int c = 0; c < 8; c++) {
            int32_t x = x0 + c;
            if (x >= width) break;
            gray[(size_t)y * stride + (size_t)x] = clamp_uint8(y_block[r * 8 + c] + 128);
        }
    }
}

/* ================================================================
 *  Chroma upsampling (decode side)
 * ================================================================ */

/* 4:2:0: nearest-neighbor upsample 8x8 -> four 8x8 blocks covering 16x16 */
void limgi_upsample_chroma_420(const int32_t chroma_8x8[64],
                         int32_t out_tl[64], int32_t out_tr[64],
                         int32_t out_bl[64], int32_t out_br[64])
{
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            /* Source sample at (r/2, c/2) in the downsampled block
             * maps to (r, c) in each quadrant via nearest neighbor.
             * Quadrant mapping:
             *   TL: rows 0-3 of source -> rows 0-7 of TL
             *   TR: cols 4-7 of source -> cols 0-7 of TR
             *   BL: rows 4-7 of source -> rows 0-7 of BL
             *   BR: rows 4-7, cols 4-7 -> BR
             */
            int sr_top = r / 2;         /* source row for top quadrants */
            int sr_bot = 4 + r / 2;     /* source row for bottom quadrants */
            int sc_left = c / 2;        /* source col for left quadrants */
            int sc_right = 4 + c / 2;   /* source col for right quadrants */

            out_tl[r * 8 + c] = chroma_8x8[sr_top * 8 + sc_left];
            out_tr[r * 8 + c] = chroma_8x8[sr_top * 8 + sc_right];
            out_bl[r * 8 + c] = chroma_8x8[sr_bot * 8 + sc_left];
            out_br[r * 8 + c] = chroma_8x8[sr_bot * 8 + sc_right];
        }
    }
}

/* 4:2:2: nearest-neighbor upsample 8x8 -> two 8x8 blocks (left, right)
 * covering 16x8 pixels (horizontal-only downsample). */
void limgi_upsample_chroma_422(const int32_t chroma_8x8[64],
                         int32_t out_left[64], int32_t out_right[64])
{
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            int sc_left  = c / 2;
            int sc_right = 4 + c / 2;
            out_left[r * 8 + c]  = chroma_8x8[r * 8 + sc_left];
            out_right[r * 8 + c] = chroma_8x8[r * 8 + sc_right];
        }
    }
}
