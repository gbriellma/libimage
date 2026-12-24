/* Encodes an image that is never whole in memory: the rows come one at a time. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

enum { WIDTH = 640, HEIGHT = 480 };

static int to_file(void *file, const uint8_t *data, size_t length)
{
    return fwrite(data, 1, length, file) != length;
}

/* In place of a camera or a sensor. */
static void read_row(int y, uint8_t *row)
{
    for (int x = 0; x < WIDTH; x++) {
        row[3 * x] = (uint8_t)(255 * x / WIDTH);
        row[3 * x + 1] = (uint8_t)(255 * y / HEIGHT);
        row[3 * x + 2] = (uint8_t)((x / 40 + y / 40) % 2 ? 200 : 60);
    }
}

int main(void)
{
    limg_params_t params = {.quality = 75, .subsampling = LIMG_SUBSAMP_420};
    uint8_t row[3 * WIDTH];
    limg_stream_t *stream;
    FILE *file = fopen("strips.jpg", "wb");
    if (!file) return 1;

    stop_if_error(limg_stream_open(WIDTH, HEIGHT, LIMG_FORMAT_RGB888, &params, to_file, file, &stream));
    for (int y = 0; y < HEIGHT; y++) {
        read_row(y, row);
        limg_stream_write_rows(stream, row, 0, 1);
    }
    limg_error_t err = limg_stream_close(stream);   /* also reports an error of the rows */
    long size = ftell(file);
    if (fclose(file) != 0 && err == LIMG_SUCCESS) err = LIMG_ERROR_WRITE_FAILED;
    stop_if_error(err);

    printf("strips.jpg: %ld bytes, with one row of %zu bytes at a time\n", size, sizeof(row));
    return 0;
}
