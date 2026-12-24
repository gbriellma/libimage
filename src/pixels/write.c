/* write.c - 8x8 blocks back to pixels */

#include "core/internal.h"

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
