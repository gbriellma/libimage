/* jfif.c - Baseline JPEG encoder that writes standard .jpg streams
 *
 * Works one row of MCUs at a time and hands the bytes to a callback, so the
 * image never has to be in memory as a whole. Coding follows ITU-T T.81:
 * Annex F.1.2 (DC prediction and Huffman coding), Annex K.3 (tables) and
 * Annex B (markers), with the JFIF 1.02 APP0 segment.
 *
 * The approximate transforms are orthogonal up to a diagonal that quantization
 * absorbs. The file therefore declares the plain step q, and any decoder
 * reconstructs it with the exact inverse DCT.
 */

#include "../include/libimage.h"
#include "../include/internal.h"

#define JFIF_MAX_DIMENSION 65535
#define JFIF_BUFFER_SIZE   512

/* T.81 Tables K.3 to K.6: codes per length, then symbols in code order. */
static const uint8_t DC_BITS[2][16] = {
    {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0},
    {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}
};
static const uint8_t DC_SYMBOLS[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};

static const uint8_t AC_BITS[2][16] = {
    {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d},
    {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}
};
static const uint8_t AC_SYMBOLS[2][162] = {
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

typedef struct {
    uint16_t code[256];
    uint8_t  length[256];
} huffman_t;

struct limg_stream {
    int32_t width, height;
    int32_t rows_received;
    int32_t strip_rows;         /* rows waiting in strip */
    int components;
    limg_format_t format;
    size_t row_bytes;
    int luma_x, luma_y;         /* luma blocks per MCU in each direction */
    limg_error_t error;         /* first error; later calls return it */

    void (*dct)(const int32_t *, int32_t *);
    uint32_t reciprocal[2][64];
    int32_t dc_previous[3];
    huffman_t dc_codes[2], ac_codes[2];

    limg_write_fn write;
    void *context;
    uint32_t bits;              /* pending bits, right-aligned */
    int bit_count;              /* always below 8 between symbols */
    size_t used;
    uint8_t buffer[JFIF_BUFFER_SIZE];

    uint8_t *strip;             /* one row of MCUs; allocated on first use */
};

/* ========== Output ========== */

static void flush_buffer(limg_stream_t *s)
{
    if (s->error == LIMG_SUCCESS && s->used > 0 &&
            s->write(s->context, s->buffer, s->used) != 0)
        s->error = LIMG_ERROR_WRITE_FAILED;
    s->used = 0;
}

static inline void put_byte(limg_stream_t *s, uint8_t value)
{
    if (s->used == JFIF_BUFFER_SIZE) flush_buffer(s);
    s->buffer[s->used++] = value;
}

static void put_u16(limg_stream_t *s, uint32_t value)
{
    put_byte(s, (uint8_t)(value >> 8));
    put_byte(s, (uint8_t)value);
}

static void put_bytes(limg_stream_t *s, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; i++) put_byte(s, data[i]);
}

/* At most 16 bits at a time, on top of the 7 that can be pending. */
static inline void put_bits(limg_stream_t *s, uint32_t value, int length)
{
    s->bits = (s->bits << length) | value;
    s->bit_count += length;
    while (s->bit_count >= 8) {
        uint8_t byte = (uint8_t)(s->bits >> (s->bit_count - 8));
        put_byte(s, byte);
        if (byte == 0xFF) put_byte(s, 0x00);   /* T.81 F.1.2.3 */
        s->bit_count -= 8;
    }
}

/* ========== Tables and markers ========== */

/* T.81 Annex C: consecutive codes, doubled at each new length. */
static void build_huffman(huffman_t *table, const uint8_t bits[16], const uint8_t *symbols)
{
    uint32_t code = 0;
    int k = 0;
    for (int length = 1; length <= 16; length++, code <<= 1) {
        for (int i = 0; i < bits[length - 1]; i++, k++, code++) {
            table->code[symbols[k]] = (uint16_t)code;
            table->length[symbols[k]] = (uint8_t)length;
        }
    }
}

static void write_huffman_table(limg_stream_t *s, int id, const uint8_t bits[16],
                                const uint8_t *symbols)
{
    int count = 0;
    for (int i = 0; i < 16; i++) count += bits[i];
    put_u16(s, 0xFFC4);
    put_u16(s, (uint32_t)(2 + 1 + 16 + count));
    put_byte(s, (uint8_t)id);
    put_bytes(s, bits, 16);
    put_bytes(s, symbols, (size_t)count);
}

static void write_headers(limg_stream_t *s, const int32_t quant[2][64])
{
    static const uint8_t APP0[] = {
        0xFF, 0xD8,                         /* SOI */
        0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 2,
        0, 0, 1, 0, 1, 0, 0                 /* square pixels, no thumbnail */
    };
    int tables = s->components == 1 ? 1 : 2;

    put_bytes(s, APP0, sizeof(APP0));

    for (int t = 0; t < tables; t++) {
        put_u16(s, 0xFFDB);
        put_u16(s, 2 + 1 + 64);
        put_byte(s, (uint8_t)t);            /* 8-bit precision */
        for (int i = 0; i < 64; i++) put_byte(s, (uint8_t)quant[t][limgi_ZIGZAG_SCAN[i]]);
    }

    put_u16(s, 0xFFC0);                     /* baseline sequential */
    put_u16(s, (uint32_t)(8 + 3 * s->components));
    put_byte(s, 8);
    put_u16(s, (uint32_t)s->height);
    put_u16(s, (uint32_t)s->width);
    put_byte(s, (uint8_t)s->components);
    for (int c = 0; c < s->components; c++) {
        put_byte(s, (uint8_t)(c + 1));
        put_byte(s, c == 0 ? (uint8_t)(s->luma_x << 4 | s->luma_y) : 0x11);
        put_byte(s, c != 0);
    }

    for (int t = 0; t < tables; t++) {
        write_huffman_table(s, t, DC_BITS[t], DC_SYMBOLS);
        write_huffman_table(s, 0x10 | t, AC_BITS[t], AC_SYMBOLS[t]);
    }

    put_u16(s, 0xFFDA);
    put_u16(s, (uint32_t)(6 + 2 * s->components));
    put_byte(s, (uint8_t)s->components);
    for (int c = 0; c < s->components; c++) {
        put_byte(s, (uint8_t)(c + 1));
        put_byte(s, c == 0 ? 0x00 : 0x11);
    }
    put_byte(s, 0);
    put_byte(s, 63);
    put_byte(s, 0);
}

/* ========== Entropy coding ========== */

static inline int bit_width(uint32_t value)
{
    int width = 0;
    while (value) { width++; value >>= 1; }
    return width;
}

static inline int32_t clamp_level(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

/* A Huffman symbol, then the value itself in its low `size` bits (F.1.2.1). */
static inline void put_symbol(limg_stream_t *s, const huffman_t *table, int symbol,
                              int32_t value, int size)
{
    put_bits(s, table->code[symbol], table->length[symbol]);
    if (size > 0) {
        uint32_t extra = (uint32_t)(value < 0 ? value - 1 : value);
        put_bits(s, extra & ((1u << size) - 1u), size);
    }
}

static void encode_block(limg_stream_t *s, const int32_t samples[64], int component)
{
    int t = component != 0;
    int32_t coeffs[64], levels[64], dc, diff;
    int run = 0;

    s->dct(samples, coeffs);
    limgi_quantize_reciprocal(coeffs, s->reciprocal[t], levels);

    /* Baseline limits: AC fits 10 bits and a DC difference fits 11. */
    dc = clamp_level(levels[0], -1024, 1023);
    diff = dc - s->dc_previous[component];
    s->dc_previous[component] = dc;
    int size = bit_width((uint32_t)abs(diff));
    put_symbol(s, &s->dc_codes[t], size, diff, size);

    for (int i = 1; i < 64; i++) {
        int32_t level = clamp_level(levels[limgi_ZIGZAG_SCAN[i]], -1023, 1023);
        if (level == 0) { run++; continue; }
        for (; run > 15; run -= 16) put_symbol(s, &s->ac_codes[t], 0xF0, 0, 0);
        size = bit_width((uint32_t)abs(level));
        put_symbol(s, &s->ac_codes[t], run << 4 | size, level, size);
        run = 0;
    }
    if (run > 0) put_symbol(s, &s->ac_codes[t], 0x00, 0, 0);
}

/* Encodes one row of MCUs. Missing rows and columns replicate the edge. */
static void encode_strip(limg_stream_t *s, const uint8_t *pixels, size_t stride, int32_t rows)
{
    limgi_source_t source = {pixels, stride, s->width, rows, s->format};
    int32_t mcus = codec_ceil_div_pos(s->width, 8 * s->luma_x);
    int32_t block[64], cr[64];

    for (int32_t m = 0; m < mcus && s->error == LIMG_SUCCESS; m++) {
        CODEC_YIELD_EVERY(m, 64);
        for (int y = 0; y < s->luma_y; y++) {
            for (int x = 0; x < s->luma_x; x++) {
                limgi_extract_luma(&source, m * s->luma_x + x, y, block);
                encode_block(s, block, 0);
            }
        }
        if (s->components == 1) continue;

        limgi_extract_chroma(&source, m, 0, s->luma_x, s->luma_y, block, cr);
        encode_block(s, block, 1);
        encode_block(s, cr, 2);
    }
}

/* ========== Public API ========== */

/* Marker segments of a color file: 18 + 2 for SOI and APP0, 2 * 69 for DQT, 19
 * for SOF0, 2 * (33 + 183) for DHT, 14 for SOS and 2 for EOI. */
#define MAX_HEADER_BYTES 625u

/* The longest block has a DC difference (11-bit code, 11 bits) and 63 levels
 * (16-bit codes, 10 bits): 1660 bits, or 208 bytes. Stuffing can double them. */
#define MAX_BLOCK_BYTES  416u

size_t limg_jfif_max_size(int32_t width, int32_t height, limg_format_t format,
                          const limg_params_t *params)
{
    uint64_t mcus, blocks, total;
    int step_x = 1, step_y = 1;

    if (!params || limg_row_bytes(width, format) == 0 || height <= 0) return 0;
    if (width > JFIF_MAX_DIMENSION || height > JFIF_MAX_DIMENSION) return 0;
    if (!limgi_valid_subsampling(params->subsampling)) return 0;
    if (format != LIMG_FORMAT_GRAY8) {
        step_x = limgi_chroma_step_x(params->subsampling);
        step_y = limgi_chroma_step_y(params->subsampling);
    }
    mcus = (uint64_t)codec_ceil_div_pos(width, 8 * step_x) *
           (uint64_t)codec_ceil_div_pos(height, 8 * step_y);
    blocks = mcus * (uint64_t)(step_x * step_y + (format == LIMG_FORMAT_GRAY8 ? 0 : 2));
    total = MAX_HEADER_BYTES + blocks * MAX_BLOCK_BYTES;
    return total <= SIZE_MAX ? (size_t)total : 0;
}

limg_error_t limg_stream_open(int32_t width, int32_t height, limg_format_t format,
                              const limg_params_t *params, limg_write_fn write, void *context,
                              limg_stream_t **stream)
{
    int32_t quant[2][64];
    limg_stream_t *s;

    if (!stream) return LIMG_ERROR_NULL_POINTER;
    *stream = NULL;
    if (!params || !write) return LIMG_ERROR_NULL_POINTER;
    if (width <= 0 || height <= 0 || width > JFIF_MAX_DIMENSION || height > JFIF_MAX_DIMENSION)
        return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_format(format)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_dct_method(params->dct_method) || params->dct_method == LIMG_DCT_IDENTITY)
        return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_valid_subsampling(params->subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_quality_factor(params->quality_factor)) return LIMG_ERROR_INVALID_QUALITY;

    s = (limg_stream_t *)codec_alloc_zero_small_bytes(sizeof(*s));
    if (!s) return LIMG_ERROR_ALLOCATION_FAILED;

    s->width = width;
    s->height = height;
    s->format = format;
    s->row_bytes = limg_row_bytes(width, format);
    s->components = format == LIMG_FORMAT_GRAY8 ? 1 : 3;
    s->luma_x = s->components == 1 ? 1 : limgi_chroma_step_x(params->subsampling);
    s->luma_y = s->components == 1 ? 1 : limgi_chroma_step_y(params->subsampling);
    s->dct = limgi_forward_dct(params->dct_method);
    s->write = write;
    s->context = context;

    limgi_scale_quant_table(limgi_Q50_LUMA, params->quality_factor, quant[0]);
    limgi_scale_quant_table(limgi_Q50_CHROMA, params->quality_factor, quant[1]);
    for (int t = 0; t < 2; t++) {
        for (int i = 0; i < 64; i++) {
            if (quant[t][i] > 255) quant[t][i] = 255;   /* baseline DQT is 8-bit */
            if (params->flags & LIMG_FLAG_SKIP_QUANTIZATION) quant[t][i] = 1;
        }
        limgi_quant_reciprocals(quant[t], params->dct_method, s->reciprocal[t]);
        build_huffman(&s->dc_codes[t], DC_BITS[t], DC_SYMBOLS);
        build_huffman(&s->ac_codes[t], AC_BITS[t], AC_SYMBOLS[t]);
    }

    write_headers(s, (const int32_t (*)[64])quant);
    *stream = s;
    return LIMG_SUCCESS;
}

limg_error_t limg_stream_write_rows(limg_stream_t *s, const uint8_t *rows, size_t stride,
                                    int32_t count)
{
    if (!s || !rows) return LIMG_ERROR_NULL_POINTER;

    size_t row_bytes = s->row_bytes;
    int32_t mcu_rows = 8 * s->luma_y;

    if (stride == 0) stride = row_bytes;
    if (count < 0 || count > s->height - s->rows_received || stride < row_bytes)
        return LIMG_ERROR_INVALID_DIMENSIONS;

    while (count > 0 && s->error == LIMG_SUCCESS) {
        int32_t missing = s->height - s->rows_received;
        int32_t taken = missing < mcu_rows ? missing : mcu_rows;

        if (s->strip_rows == 0 && count >= taken) {
            encode_strip(s, rows, stride, taken);       /* no copy needed */
        } else {
            if (!s->strip) {
                s->strip = (uint8_t *)CODEC_MALLOC_SMALL(row_bytes * (size_t)mcu_rows);
                if (!s->strip) return s->error = LIMG_ERROR_ALLOCATION_FAILED;
            }
            taken = 1;
            memcpy(s->strip + row_bytes * (size_t)s->strip_rows, rows, row_bytes);
            s->strip_rows++;
            if (s->strip_rows == mcu_rows || missing == 1) {
                encode_strip(s, s->strip, row_bytes, s->strip_rows);
                s->strip_rows = 0;
            }
        }
        s->rows_received += taken;
        rows += stride * (size_t)taken;
        count -= taken;
    }
    return s->error;
}

limg_error_t limg_stream_close(limg_stream_t *s)
{
    limg_error_t error;

    if (!s) return LIMG_ERROR_NULL_POINTER;
    if (s->error == LIMG_SUCCESS && s->rows_received < s->height)
        s->error = LIMG_ERROR_INCOMPLETE_IMAGE;
    if (s->error == LIMG_SUCCESS) {
        if (s->bit_count > 0) put_bits(s, 0x7F >> (s->bit_count - 1), 8 - s->bit_count);
        put_u16(s, 0xFFD9);
        flush_buffer(s);
    }
    error = s->error;
    CODEC_FREE(s->strip);
    CODEC_FREE(s);
    return error;
}

limg_error_t limg_jfif_encode(const limg_image_t *image, const limg_params_t *params,
                              limg_write_fn write, void *context)
{
    limg_stream_t *s;
    limg_error_t error;

    if (!image || !image->data) return LIMG_ERROR_NULL_POINTER;
    error = limg_stream_open(image->width, image->height, image->format, params,
                             write, context, &s);
    if (error != LIMG_SUCCESS) return error;
    limg_stream_write_rows(s, image->data, image->stride, image->height);
    return limg_stream_close(s);        /* also reports a failed write_rows */
}

typedef struct {
    uint8_t *out;
    size_t capacity, length;
} memory_sink_t;

/* Keeps counting past the end, so that the caller learns the size it needs. */
static int write_to_memory(void *context, const uint8_t *data, size_t length)
{
    memory_sink_t *sink = (memory_sink_t *)context;
    if (sink->length <= sink->capacity && length <= sink->capacity - sink->length)
        memcpy(sink->out + sink->length, data, length);
    sink->length += length;
    return 0;
}

limg_error_t limg_jfif_encode_buffer(const limg_image_t *image, const limg_params_t *params,
                                     uint8_t *out, size_t capacity, size_t *length)
{
    memory_sink_t sink = {out, capacity, 0};
    limg_error_t error;

    if (!length) return LIMG_ERROR_NULL_POINTER;
    *length = 0;
    if (!out && capacity > 0) return LIMG_ERROR_NULL_POINTER;
    error = limg_jfif_encode(image, params, write_to_memory, &sink);
    if (error != LIMG_SUCCESS) return error;
    *length = sink.length;
    return sink.length <= capacity ? LIMG_SUCCESS : LIMG_ERROR_BUFFER_TOO_SMALL;
}
