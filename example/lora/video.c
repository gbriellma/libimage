/* Encodes a video with a budget of bytes per frame, and decodes it. An easy scene like this one spends less. */

#include "../common/picture.h"

#include <stdio.h>

enum { WIDTH = 128, HEIGHT = 128 };

int main(void)
{
    static uint8_t pixels[WIDTH * HEIGHT], data[LORA_FRAME_MAX];
    lora_codec_t *encoder = lora_open(NULL, WIDTH, HEIGHT);     /* NULL: the default options */
    lora_codec_t *decoder = lora_open(NULL, WIDTH, HEIGHT);
    if (!encoder || !decoder) return 1;

    lora_rate_t rate;
    lora_rate_start(&rate, 200, 200, 26);       /* bytes per frame, bytes that may wait, and least dB */
    for (int k = 0; k < 20; k++) {
        lora_info_t info;
        make_frame(k, pixels, WIDTH, HEIGHT);
        int size = lora_encode_rate(encoder, &rate, pixels, 0, 200, data, sizeof(data), &info);
        if (size < 0 || lora_decode(decoder, data, size, NULL) < 0) return 1;
        printf("frame %2d %5d bytes %5.1f dB%s\n", k, size,
               psnr(pixels, lora_picture(decoder), sizeof(pixels)), info.intra ? "  complete" : "");
    }
    lora_close(encoder);
    lora_close(decoder);
    return 0;
}
