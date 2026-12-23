/* Test image and cases, shared by the firmware and by reference.c on the PC. */
#ifndef WORKLOAD_H
#define WORKLOAD_H

#include "jpeg_codec.h"

#define IMAGE_WIDTH   320
#define IMAGE_HEIGHT  240
#define IMAGE_QUALITY 0.5f

static const char *const METHOD_NAMES[] = {
    "loeffler", "matrix", "rdct", "silveira_j3", "silveira_j7"
};

/* Integer-only image, so that every platform produces the same pixels:
 * gradients, a disc with hard edges and a textured corner. */
static inline void make_rows(uint8_t *rgb, int first_row, int count)
{
    for (int y = first_row; y < first_row + count; y++) {
        for (int x = 0; x < IMAGE_WIDTH; x++) {
            int dx = x - 160, dy = y - 110;
            int texture = (x > 200 && y > 150) ? ((x * 37 ^ y * 91) & 63) : 0;
            int disc = dx * dx + dy * dy < 4900 ? 70 : 0;
            *rgb++ = (uint8_t)(x * 160 / IMAGE_WIDTH + disc / 2 + texture / 2);
            *rgb++ = (uint8_t)(y * 150 / IMAGE_HEIGHT + disc + texture / 2);
            *rgb++ = (uint8_t)(200 - (x + y) * 160 / (IMAGE_WIDTH + IMAGE_HEIGHT) + texture / 2);
        }
    }
}

typedef struct {
    size_t length;
    uint32_t hash;      /* FNV-1a */
} output_t;

static inline int hash_output(void *context, const uint8_t *data, size_t length)
{
    output_t *out = (output_t *)context;
    out->length += length;
    while (length--) out->hash = (out->hash ^ *data++) * 16777619u;
    return 0;
}

typedef struct {
    jpeg_dct_method_t method;
    jpeg_subsampling_t subsampling;
    output_t expected;
} case_t;

#endif
