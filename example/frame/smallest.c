/* Only the data, without any header: for a receiver that already knows every parameter. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

/* What both sides agreed on. */
static const limg_params_t PARAMS = {.quality = 75, .subsampling = LIMG_SUBSAMP_420};
enum { WIDTH = 128, HEIGHT = 96 };

int main(void)
{
    static uint8_t payload[32768];
    uint8_t *pixels = make_picture(WIDTH, HEIGHT);
    limg_image_t image = {.width = WIDTH, .height = HEIGHT, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_compressed_t *compressed;

    /* Sender */
    stop_if_error(limg_compress(&image, &PARAMS, &compressed));
    int32_t size = limg_frame_payload_encode(compressed, LIMG_FRAME_HUFFMAN, payload, sizeof(payload));
    limg_free_compressed(compressed);
    if (size < 0) return 1;

    /* Receiver */
    limg_compressed_t *received = limg_frame_alloc_compressed(WIDTH, HEIGHT, PARAMS.subsampling, LIMG_COLORSPACE_RGB);
    if (!received) return 1;
    received->dct_method = PARAMS.dct_method;
    received->quality_factor = limg_quality_to_factor(PARAMS.quality);
    if (limg_frame_payload_decode(payload, size, LIMG_FRAME_HUFFMAN, received) < 0) return 1;
    limg_image_t *decoded;
    stop_if_error(limg_decompress(received, &decoded));
    printf("%d bytes, %.1f dB\n", (int)size, psnr(pixels, decoded->data, WIDTH * HEIGHT * 3));

    limg_free_image(decoded);
    limg_free_compressed(received);
    free(pixels);
    return 0;
}
