/* A frame has all that the receiver needs, and tells if it was damaged on the way. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    /* Sender */
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75, .dct_method = LIMG_DCT_SILVEIRA_J7};
    limg_compressed_t *compressed;
    stop_if_error(limg_compress(&image, &params, &compressed));
    size_t capacity = limg_frame_max_size(compressed), size;
    uint8_t *frame = malloc(capacity);
    if (!frame) return 1;
    stop_if_error(limg_frame_encode(compressed, LIMG_FRAME_HUFFMAN, frame, capacity, &size));
    limg_free_compressed(compressed);

    /* Receiver: the first 26 bytes tell how many there are */
    limg_frame_info_t info;
    stop_if_error(limg_frame_info(frame, LIMG_FRAME_V4_HEADER_SIZE, &info));
    printf("%dx%d in %zu bytes\n", (int)info.width, (int)info.height, info.frame_size);

    limg_compressed_t *received;
    limg_image_t *decoded;
    stop_if_error(limg_frame_decode(frame, size, NULL, &received));
    stop_if_error(limg_decompress(received, &decoded));
    printf("received with %.1f dB\n", psnr(pixels, decoded->data, 128 * 96 * 3));
    limg_free_image(decoded);
    limg_free_compressed(received);

    frame[size / 2] ^= 1;                       /* a single wrong bit */
    printf("damaged: %s\n", limg_error_string(limg_frame_decode(frame, size, NULL, &received)));
    free(frame);
    free(pixels);
    return 0;
}
