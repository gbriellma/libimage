/* entropy.c - Huffman coding of quantized blocks, as in baseline JPEG
 *
 * Shared by the .jpg writer and by the compact payload of the frames.
 * Follows ITU-T T.81: Annex F.1.2 (DC prediction and codes), Annex C (code
 * assignment) and Annex K.2 and K.3 (optimal and typical tables).
 */

#include "../include/entropy.h"

#define MAX_DC_SYMBOLS 12
#define MAX_AC_SYMBOLS 162

/* T.81 Tables K.3 to K.6: codes per length, then symbols in code order. */
static const uint8_t DC_BITS[2][16] = {
    {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0},
    {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}
};
static const uint8_t DC_SYMBOLS[MAX_DC_SYMBOLS] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};

static const uint8_t AC_BITS[2][16] = {
    {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d},
    {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}
};
static const uint8_t AC_SYMBOLS[2][MAX_AC_SYMBOLS] = {
    {
        0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
        0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
        0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
        0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
        0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
        0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
        0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
        0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
        0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
        0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
        0xf9, 0xfa
    },
    {
        0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
        0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
        0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
        0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
        0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
        0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
        0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
        0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
        0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
        0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
        0xf9, 0xfa
    }
};

void limgi_standard_huffman(limgi_huffman_spec_t spec[2][2])
{
    memset(spec, 0, 4 * sizeof(spec[0][0]));
    for (int t = 0; t < 2; t++) {
        memcpy(spec[0][t].bits, DC_BITS[t], 16);
        memcpy(spec[0][t].symbols, DC_SYMBOLS, MAX_DC_SYMBOLS);
        memcpy(spec[1][t].bits, AC_BITS[t], 16);
        memcpy(spec[1][t].symbols, AC_SYMBOLS[t], MAX_AC_SYMBOLS);
    }
}

int limgi_huffman_count(const limgi_huffman_spec_t *spec)
{
    int count = 0;
    for (int i = 0; i < 16; i++) count += spec->bits[i];
    return count;
}

/* T.81 Annex C: consecutive codes, doubled at each new length. */
void limgi_build_codes(limgi_huffman_t *table, const limgi_huffman_spec_t *spec)
{
    uint32_t code = 0;
    int k = 0;
    memset(table, 0, sizeof(*table));
    for (int length = 1; length <= 16; length++, code <<= 1) {
        for (int i = 0; i < spec->bits[length - 1]; i++, k++, code++) {
            table->code[spec->symbols[k]] = (uint16_t)code;
            table->length[spec->symbols[k]] = (uint8_t)length;
        }
    }
}

/* T.81 K.2: Huffman's algorithm, then longer codes are folded into 16 bits.
 * Symbol 256 is a placeholder that keeps the all-ones code out of use. */
void limgi_optimal_huffman(limgi_huffman_spec_t *spec, uint32_t frequency[257])
{
    int16_t next[257];
    uint8_t size[257];
    int16_t count[258] = {0};       /* codes per length before folding */
    int scale = 0;
    int longest = 0, k = 0;

    memset(size, 0, sizeof(size));
    memset(spec, 0, sizeof(*spec));
    for (int i = 0; i < 257; i++) {
        next[i] = -1;
        if (frequency[i] >> 23) scale = 9;      /* the sum must fit 32 bits */
    }
    for (int i = 0; i < 257 && scale; i++)
        if (frequency[i]) frequency[i] = (frequency[i] >> scale) + 1;
    frequency[256] = 1;

    for (;;) {
        /* The two least frequent trees; ties go to the largest symbol. */
        int a = -1, b = -1;
        for (int i = 0; i < 257; i++)
            if (frequency[i] && (a < 0 || frequency[i] <= frequency[a])) a = i;
        for (int i = 0; i < 257; i++)
            if (frequency[i] && i != a && (b < 0 || frequency[i] <= frequency[b])) b = i;
        if (b < 0) break;

        frequency[a] += frequency[b];
        frequency[b] = 0;
        for (size[a]++; next[a] >= 0; size[a]++) a = next[a];
        next[a] = (int16_t)b;
        for (size[b]++; next[b] >= 0; size[b]++) b = next[b];
    }

    for (int i = 0; i < 257; i++) {
        if (!size[i]) continue;
        count[size[i]]++;
        if (size[i] > longest) longest = size[i];
    }
    for (int i = longest; i > 16; i--) {
        while (count[i] > 0) {
            int shorter = i - 2;
            while (count[shorter] == 0) shorter--;
            count[i] -= 2;
            count[i - 1]++;
            count[shorter + 1] += 2;
            count[shorter]--;
        }
    }
    int last = longest < 16 ? longest : 16;
    while (last > 0 && count[last] == 0) last--;
    count[last]--;                  /* the placeholder */

    for (int i = 1; i <= 16; i++) spec->bits[i - 1] = (uint8_t)count[i];
    for (int length = 1; length <= longest; length++)
        for (int i = 0; i < 256; i++)
            if (size[i] == length) spec->symbols[k++] = (uint8_t)i;
}

/* ========== Writing ========== */

void limgi_flush(limgi_writer_t *w)
{
    if (w->error == LIMG_SUCCESS && w->used > 0 && w->write(w->context, w->buffer, w->used) != 0)
        w->error = LIMG_ERROR_WRITE_FAILED;
    w->used = 0;
}

/* At most 16 bits at a time, on top of the 7 that can be pending. */
static inline void put_bits(limgi_writer_t *w, uint32_t value, int length)
{
    w->bits = (w->bits << length) | value;
    w->bit_count += length;
    while (w->bit_count >= 8) {
        uint8_t byte = (uint8_t)(w->bits >> (w->bit_count - 8));
        limgi_put_byte(w, byte);
        if (byte == 0xFF && w->stuffing) limgi_put_byte(w, 0x00);   /* T.81 F.1.2.3 */
        w->bit_count -= 8;
    }
}

void limgi_finish_bits(limgi_writer_t *w)
{
    if (w->bit_count > 0) put_bits(w, 0x7F >> (w->bit_count - 1), 8 - w->bit_count);
}

static inline int bit_width(uint32_t value)
{
    int width = 0;
    while (value) { width++; value >>= 1; }
    return width;
}

/* A Huffman symbol, then the value itself in its low `size` bits (F.1.2.1). */
static inline void put_symbol(limgi_entropy_t *e, int ac, int t, int symbol, int32_t value, int size)
{
    if (LIMG_ENABLE_OPTIMAL_HUFFMAN && e->frequency) {             /* first pass of the optimization */
        if (e->frequency[ac][t][symbol] != UINT32_MAX) e->frequency[ac][t][symbol]++;
        return;
    }
    put_bits(&e->writer, e->codes[ac][t].code[symbol], e->codes[ac][t].length[symbol]);
    if (size > 0) {
        uint32_t extra = (uint32_t)(value < 0 ? value - 1 : value);
        put_bits(&e->writer, extra & ((1u << size) - 1u), size);
    }
}

void limgi_encode_levels(limgi_entropy_t *e, const int32_t levels[64], int component)
{
    int t = component != 0, run = 0;
    int32_t diff = levels[0] - e->dc_previous[component];
    int size = bit_width((uint32_t)abs(diff));

    e->dc_previous[component] = levels[0];
    put_symbol(e, 0, t, size, diff, size);

    for (int i = 1; i < 64; i++) {
        int32_t level = levels[limgi_ZIGZAG_SCAN[i]];
        if (level == 0) { run++; continue; }
        for (; run > 15; run -= 16) put_symbol(e, 1, t, 0xF0, 0, 0);
        size = bit_width((uint32_t)abs(level));
        put_symbol(e, 1, t, run << 4 | size, level, size);
        run = 0;
    }
    if (run > 0) put_symbol(e, 1, t, 0x00, 0, 0);
}
