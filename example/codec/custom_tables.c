/* Quantization tables of your own: here, finer steps for the color. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

static double quality_of(const limg_image_t *image, const limg_quant_tables_t *tables)
{
    limg_params_t params = {.quality = 50, .tables = tables};   /* NULL: the tables of the standard */
    limg_compressed_t *compressed;
    limg_image_t *decoded;
    stop_if_error(limg_compress(image, &params, &compressed));
    stop_if_error(limg_decompress(compressed, &decoded));
    double result = psnr(image->data, decoded->data, (size_t)image->width * image->height * 3);
    limg_free_image(decoded);
    limg_free_compressed(compressed);
    return result;
}

int main(void)
{
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_quant_tables_t tables;

    limg_standard_tables(&tables);              /* a starting point */
    for (int i = 0; i < 64; i++) tables.chroma[i] = (uint8_t)((tables.chroma[i] + 1) / 2);

    printf("standard tables  %.1f dB\n", quality_of(&image, NULL));
    printf("finer color      %.1f dB\n", quality_of(&image, &tables));
    free(pixels);
    return 0;
}
