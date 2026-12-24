/* Changes the options of the codec. Both sides need the same ones, which are not sent. */

#include "../common/picture.h"

#include <stdio.h>

enum { WIDTH = 128, HEIGHT = 128 };

static void show(const char *name, const lora_config_t *config)
{
    static uint8_t pixels[WIDTH * HEIGHT], data[LORA_FRAME_MAX];
    lora_codec_t *encoder = lora_open(config, WIDTH, HEIGHT), *decoder = lora_open(config, WIDTH, HEIGHT);
    int total = 0;
    double sum = 0;
    for (int k = 0; encoder && decoder && k < 20; k++) {
        make_frame(k, pixels, WIDTH, HEIGHT);
        int size = lora_encode(encoder, pixels, 0, 24, data, sizeof(data), NULL);
        if (size < 0 || lora_decode(decoder, data, size, NULL) < 0) break;
        total += size;
        sum += psnr(pixels, lora_picture(decoder), sizeof(pixels));
    }
    printf("%-26s %4d bytes per frame, %.1f dB\n", name, total / 20, sum / 20);
    lora_close(encoder);
    lora_close(decoder);
}

int main(void)
{
    lora_config_t config;
    lora_default_config(&config);
    show("default", &config);

    config.tool[LORA_SIZES] = 1;                /* bits: 1 = 4x4, 2 = 8x8, 4 = 16x16 */
    show("only the 4x4 transform", &config);

    lora_default_config(&config);
    config.tool[LORA_GOLD] = 0;                 /* one reference: less work for the encoder */
    config.tool[LORA_BOTH] = 0;
    show("without second reference", &config);
    return 0;
}
