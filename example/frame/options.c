/* Size of a frame with each option. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint8_t *pixels = make_picture(128, 96);
    limg_image_t image = {.width = 128, .height = 96, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_quant_tables_t tables;
    limg_standard_tables(&tables);
    tables.luma[0] = 8;
    limg_params_t params = {.quality = 75, .tables = &tables};
    limg_compressed_t *compressed, *received;
    stop_if_error(limg_compress(&image, &params, &compressed));

    static const struct {
        const char *name;
        uint32_t flags;
    } options[] = {
        {"default", 0},
        {"Huffman codes", LIMG_FRAME_HUFFMAN},
        {"  and no CRC of the payload", LIMG_FRAME_HUFFMAN | LIMG_FRAME_NO_PAYLOAD_CRC},
        {"  and no custom tables", LIMG_FRAME_HUFFMAN | LIMG_FRAME_NO_PAYLOAD_CRC | LIMG_FRAME_OMIT_TABLES},
    };
    size_t capacity = limg_frame_max_size(compressed), size = 0;
    uint8_t *frame = malloc(capacity);
    if (!frame) return 1;
    for (int i = 0; i < 4; i++) {
        stop_if_error(limg_frame_encode(compressed, options[i].flags, frame, capacity, &size));
        printf("%-30s %6zu bytes\n", options[i].name, size);
    }

    /* The last one only decodes with the tables, which the receiver must already have. */
    stop_if_error(limg_frame_decode(frame, size, &tables, &received));
    limg_free_compressed(received);
    limg_free_compressed(compressed);
    free(frame);
    free(pixels);
    return 0;
}
