/* huffman_payload.c - Compact frame payload
 *
 * All Y blocks, then all Cb, then all Cr. Each block is coded as in baseline
 * JPEG: DC as the difference from the previous block of the same plane, AC as
 * runs of zeros, both with the tables of T.81 Annex K. Unlike in a .jpg there
 * is no byte stuffing, since the length is known. Ones fill the last byte.
 */

#include "../include/entropy.h"

typedef struct {
    uint8_t *out;
    size_t capacity, length;
} sink_t;

static int write_to_sink(void *context, const uint8_t *data, size_t length)
{
    sink_t *sink = (sink_t *)context;
    if (length > sink->capacity - sink->length) return -1;
    memcpy(sink->out + sink->length, data, length);
    sink->length += length;
    return 0;
}

static int levels_in_range(const int32_t levels[64])
{
    if (levels[0] < LIMGI_DC_MIN || levels[0] > LIMGI_DC_MAX) return 0;
    for (int i = 1; i < 64; i++)
        if (levels[i] < -LIMGI_AC_MAX || levels[i] > LIMGI_AC_MAX) return 0;
    return 1;
}

limg_error_t limgi_huffman_payload_encode(const limg_compressed_t *comp,
                                          uint8_t *out, size_t capacity, size_t *length)
{
    const int32_t *planes[3] = {comp->y_quantized, comp->cb_quantized, comp->cr_quantized};
    struct { limgi_entropy_t entropy; limgi_huffman_spec_t spec[2][2]; } *state;
    sink_t sink = {out, capacity, 0};
    limg_error_t error = LIMG_SUCCESS;

    state = codec_alloc_zero_small_bytes(sizeof(*state));
    if (!state) return LIMG_ERROR_ALLOCATION_FAILED;
    limgi_standard_huffman(state->spec);
    for (int ac = 0; ac < 2; ac++)
        for (int t = 0; t < 2; t++)
            limgi_build_codes(&state->entropy.codes[ac][t], &state->spec[ac][t]);
    state->entropy.writer.write = write_to_sink;
    state->entropy.writer.context = &sink;

    for (int p = 0; p < 3 && error == LIMG_SUCCESS; p++) {
        int32_t blocks = p == 0 ? comp->num_blocks_y : comp->num_blocks_chroma;
        for (int32_t b = 0; b < blocks && error == LIMG_SUCCESS; b++) {
            CODEC_YIELD_EVERY(b, 256);
            if (!levels_in_range(planes[p] + (size_t)b * 64)) {
                error = LIMG_ERROR_UNSUPPORTED;
                break;
            }
            limgi_encode_levels(&state->entropy, planes[p] + (size_t)b * 64, p);
            error = state->entropy.writer.error;
        }
    }
    if (error == LIMG_SUCCESS) {
        limgi_finish_bits(&state->entropy.writer);
        limgi_flush(&state->entropy.writer);
        error = state->entropy.writer.error;
    }
    CODEC_FREE(state);
    if (error == LIMG_ERROR_WRITE_FAILED) return LIMG_ERROR_BUFFER_TOO_SMALL;
    *length = sink.length;
    return error;
}

/* ========== Decoding ========== */

typedef struct {
    int32_t limit[17];      /* first code beyond those of each length */
    int32_t offset[17];     /* position of a symbol minus its code */
    const uint8_t *symbols;
} decode_table_t;

typedef struct {
    const uint8_t *data;
    size_t length, position;    /* position counts bits */
    int failed;                 /* read past the end or found an unknown code */
} reader_t;

static inline int get_bit(reader_t *r)
{
    size_t byte = r->position >> 3;
    if (byte >= r->length) { r->failed = 1; return 0; }
    int bit = r->data[byte] >> (7 - (r->position & 7)) & 1;
    r->position++;
    return bit;
}

/* T.81 F.2.2.1: the values with a leading 0 bit are the negative ones. */
static int32_t get_value(reader_t *r, int size)
{
    int32_t value = 0;
    for (int i = 0; i < size; i++) value = value << 1 | get_bit(r);
    if (size > 0 && value < 1 << (size - 1)) value -= (1 << size) - 1;
    return value;
}

static int get_symbol(reader_t *r, const decode_table_t *table)
{
    int32_t code = 0;
    for (int length = 1; length <= 16; length++) {
        code = code << 1 | get_bit(r);
        if (r->failed) return 0;
        if (code < table->limit[length]) return table->symbols[code + table->offset[length]];
    }
    r->failed = 1;
    return 0;
}

static void build_decode_table(decode_table_t *table, const limgi_huffman_spec_t *spec)
{
    int32_t code = 0, k = 0;
    for (int length = 1; length <= 16; length++, code <<= 1) {
        table->offset[length] = k - code;
        code += spec->bits[length - 1];
        k += spec->bits[length - 1];
        table->limit[length] = code;
    }
    table->symbols = spec->symbols;
}

static int decode_block(reader_t *r, const decode_table_t *dc, const decode_table_t *ac,
                        int32_t *previous, int32_t levels[64])
{
    memset(levels, 0, 64 * sizeof(levels[0]));
    *previous += get_value(r, get_symbol(r, dc));
    if (r->failed || *previous < LIMGI_DC_MIN || *previous > LIMGI_DC_MAX) return 0;
    levels[0] = *previous;

    for (int k = 1; k < 64; k++) {
        int symbol = get_symbol(r, ac), size = symbol & 15;
        if (r->failed) return 0;
        if (symbol == 0x00) break;          /* the rest of the block is zero */
        k += symbol >> 4;
        if (k > 63) return 0;
        if (size > 0) levels[limgi_ZIGZAG_SCAN[k]] = get_value(r, size);
    }
    return !r->failed;
}

limg_error_t limgi_huffman_payload_decode(const uint8_t *payload, size_t length,
                                          limg_compressed_t *comp)
{
    int32_t *planes[3] = {comp->y_quantized, comp->cb_quantized, comp->cr_quantized};
    struct { limgi_huffman_spec_t spec[2][2]; decode_table_t table[2][2]; } *state;
    reader_t reader = {payload, length, 0, 0};
    int ok = 1;

    state = codec_alloc_zero_small_bytes(sizeof(*state));
    if (!state) return LIMG_ERROR_ALLOCATION_FAILED;
    limgi_standard_huffman(state->spec);
    for (int ac = 0; ac < 2; ac++)
        for (int t = 0; t < 2; t++)
            build_decode_table(&state->table[ac][t], &state->spec[ac][t]);

    for (int p = 0; p < 3; p++) {
        int32_t blocks = p == 0 ? comp->num_blocks_y : comp->num_blocks_chroma, previous = 0;
        for (int32_t b = 0; b < blocks && ok; b++) {
            CODEC_YIELD_EVERY(b, 256);
            ok = decode_block(&reader, &state->table[0][p != 0], &state->table[1][p != 0],
                              &previous, planes[p] + (size_t)b * 64);
        }
    }
    /* Only the ones that fill the last byte may be left. */
    while (ok && (reader.position & 7)) ok = get_bit(&reader);
    if (reader.position >> 3 != length) ok = 0;
    CODEC_FREE(state);
    return ok ? LIMG_SUCCESS : LIMG_ERROR_INVALID_FRAME;
}
