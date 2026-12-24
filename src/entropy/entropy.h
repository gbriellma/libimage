/* entropy.h - Huffman coding shared by the .jpg writer and the frames */

#ifndef LIMG_ENTROPY_H
#define LIMG_ENTROPY_H

#include "libimage.h"
#include "core/internal.h"

#define LIMGI_BUFFER_SIZE 512

/* Levels that baseline codes can represent: a DC difference fits 11 bits and
 * an AC level fits 10. */
#define LIMGI_DC_MIN  (-1024)
#define LIMGI_DC_MAX  1023
#define LIMGI_AC_MAX  1023

/* Codes per length, then symbols in code order, as in a DHT segment. */
typedef struct {
    uint8_t bits[16];
    uint8_t symbols[256];
} limgi_huffman_spec_t;

typedef struct {
    uint16_t code[256];
    uint8_t  length[256];
} limgi_huffman_t;

/* Bits and bytes on their way to a callback. */
typedef struct {
    limg_write_fn write;
    void *context;
    limg_error_t error;         /* first error; nothing is written after it */
    int stuffing;               /* 0x00 after each 0xFF, for .jpg */
    uint32_t bits;              /* pending bits, right-aligned */
    int bit_count;              /* always below 8 between symbols */
    size_t used;
    uint8_t buffer[LIMGI_BUFFER_SIZE];
} limgi_writer_t;

/* Tables are indexed by [0 = DC, 1 = AC][0 = luma, 1 = chroma]. */
typedef uint32_t limgi_frequency_t[2][2][257];

typedef struct {
    limgi_writer_t writer;
    int32_t dc_previous[3];
    limgi_huffman_t codes[2][2];
    uint32_t (*frequency)[2][257];  /* counts the symbols instead of writing them */
} limgi_entropy_t;

void limgi_standard_huffman(limgi_huffman_spec_t spec[2][2]);
void limgi_optimal_huffman(limgi_huffman_spec_t *spec, uint32_t frequency[257]);
int  limgi_huffman_count(const limgi_huffman_spec_t *spec);
void limgi_build_codes(limgi_huffman_t *table, const limgi_huffman_spec_t *spec);

void limgi_flush(limgi_writer_t *w);
static inline void limgi_put_byte(limgi_writer_t *w, uint8_t value)
{
    if (w->used == LIMGI_BUFFER_SIZE) limgi_flush(w);
    w->buffer[w->used++] = value;
}

/* Fills the last byte with ones. */
void limgi_finish_bits(limgi_writer_t *w);

/* One block in row order. Its levels must be within the limits above. */
void limgi_encode_levels(limgi_entropy_t *e, const int32_t levels[64], int component);

/* Compact payload of a frame. The caller has checked the structure. Levels out
 * of the limits above give LIMG_ERROR_UNSUPPORTED. */
limg_error_t limgi_huffman_payload_encode(const limg_compressed_t *comp,
                                          uint8_t *out, size_t capacity, size_t *length);
limg_error_t limgi_huffman_payload_decode(const uint8_t *payload, size_t length,
                                          limg_compressed_t *comp);

#endif /* LIMG_ENTROPY_H */
