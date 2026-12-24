/* Without the link of the library: what to do when a frame does not arrive. */

#include "../common/picture.h"

#include <stdio.h>

enum { WIDTH = 64, HEIGHT = 64 };

int main(void)
{
    static uint8_t pixels[WIDTH * HEIGHT], data[LORA_FRAME_MAX];
    lora_codec_t *encoder = lora_open(NULL, WIDTH, HEIGHT), *decoder = lora_open(NULL, WIDTH, HEIGHT);
    if (!encoder || !decoder) return 1;

    int complete = 0;                           /* the receiver asked for a complete frame */
    for (int k = 0; k < 8; k++) {
        make_frame(k, pixels, WIDTH, HEIGHT);
        int size = lora_encode(encoder, pixels, complete, 20, data, sizeof(data), NULL);    /* 20: the step */
        if (size < 0) return 1;
        complete = 0;
        if (k == 3) {
            lora_lost(decoder);                 /* the next frames depend on this one */
            printf("frame %d: lost\n", k);
        } else if (lora_decode(decoder, data, size, NULL) < 0) {
            complete = 1;
            printf("frame %d: refused, ask for a complete one\n", k);
        } else {
            printf("frame %d: %d bytes, %.1f dB\n", k, size, psnr(pixels, lora_picture(decoder), sizeof(pixels)));
        }
    }
    lora_close(encoder);
    lora_close(decoder);
    return 0;
}
