/* Many small files with the same quality: the tables go once, and each file goes without them. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t data[1024];
    size_t size;
} tables_t;

static int to_tables(void *context, const uint8_t *data, size_t length)
{
    tables_t *t = context;
    if (length > sizeof(t->data) - t->size) return 1;
    memcpy(t->data + t->size, data, length);
    t->size += length;
    return 0;
}

int main(void)
{
    enum { CAPACITY = 32768 };
    uint8_t *pixels = make_picture(160, 120), *file = malloc(CAPACITY);
    if (!file) return 1;
    limg_image_t image = {.width = 160, .height = 120, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality = 75, .subsampling = LIMG_SUBSAMP_420};

    /* Sender: the tables once, then only short files. */
    tables_t tables = {.size = 0};
    size_t size;
    stop_if_error(limg_jfif_write_tables(&params, to_tables, &tables));
    params.flags = LIMG_FLAG_JPG_OMIT_APP0 | LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES | LIMG_FLAG_JPG_OMIT_QUANT_TABLES;
    stop_if_error(limg_jfif_encode_buffer(&image, &params, file, CAPACITY, &size));
    printf("tables: %zu bytes, once; each file: %zu bytes\n", tables.size, size);

    /* Receiver: the tables without their last 2 bytes, then the file without its first 2. */
    FILE *out = fopen("joined.jpg", "wb");
    if (!out) return 1;
    int ok = fwrite(tables.data, 1, tables.size - 2, out) == tables.size - 2 &&
             fwrite(file + 2, 1, size - 2, out) == size - 2;
    if (fclose(out) != 0 || !ok) return 1;
    printf("joined.jpg: %zu bytes, which any viewer opens\n", tables.size + size - 4);
    free(file);
    free(pixels);
    return 0;
}
