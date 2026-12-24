/* jfif.c - Baseline JPEG encoder that writes standard .jpg streams
 *
 * Works one row of MCUs at a time and hands the bytes to a callback, so the
 * image never has to be in memory as a whole. Markers follow ITU-T T.81
 * Annex B, with the JFIF 1.02 APP0 segment; entropy.c codes the blocks.
 *
 * The approximate transforms are orthogonal up to a diagonal that quantization
 * absorbs. The file therefore declares the plain step q, and any decoder
 * reconstructs it with the exact inverse DCT.
 */

#include "libimage.h"
#include "core/internal.h"
#include "entropy/entropy.h"

#define JFIF_MAX_DIMENSION 65535

struct limg_stream {
    int32_t width, height;
    int32_t rows_received;
    int32_t strip_rows;         /* rows waiting in strip */
    int components;
    limg_format_t format;
    size_t row_bytes;
    int luma_x, luma_y;         /* luma blocks per MCU in each direction */
    limg_error_t error;         /* first error; later calls return it */

    limgi_kernel_t dct;
    int coefficients;
    uint32_t reciprocal[2][64];
    limgi_entropy_t entropy;

    uint8_t *strip;             /* one row of MCUs; allocated on first use */
};

/* ========== Markers ========== */

static void put_u16(limgi_writer_t *w, uint32_t value)
{
    limgi_put_byte(w, (uint8_t)(value >> 8));
    limgi_put_byte(w, (uint8_t)value);
}

static void put_bytes(limgi_writer_t *w, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; i++) limgi_put_byte(w, data[i]);
}

static void write_quant_tables(limgi_writer_t *w, int tables, const int32_t quant[2][64])
{
    for (int t = 0; t < tables; t++) {
        put_u16(w, 0xFFDB);
        put_u16(w, 2 + 1 + 64);
        limgi_put_byte(w, (uint8_t)t);      /* 8-bit precision */
        for (int i = 0; i < 64; i++) limgi_put_byte(w, (uint8_t)quant[t][limgi_ZIGZAG_SCAN[i]]);
    }
}

static void write_huffman_tables(limgi_writer_t *w, int tables, const limgi_huffman_spec_t spec[2][2])
{
    for (int t = 0; t < tables; t++) {
        for (int ac = 0; ac < 2; ac++) {
            int count = limgi_huffman_count(&spec[ac][t]);
            put_u16(w, 0xFFC4);
            put_u16(w, (uint32_t)(2 + 1 + 16 + count));
            limgi_put_byte(w, (uint8_t)(ac << 4 | t));
            put_bytes(w, spec[ac][t].bits, 16);
            put_bytes(w, spec[ac][t].symbols, (size_t)count);
        }
    }
}

static void write_headers(limg_stream_t *s, uint32_t flags, const int32_t quant[2][64],
                          const limgi_huffman_spec_t spec[2][2])
{
    static const uint8_t APP0[] = {
        0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 2,
        0, 0, 1, 0, 1, 0, 0                 /* square pixels, no thumbnail */
    };
    limgi_writer_t *w = &s->entropy.writer;
    int tables = s->components == 1 ? 1 : 2;

    put_u16(w, 0xFFD8);
    if (!(flags & LIMG_FLAG_JPG_OMIT_APP0)) put_bytes(w, APP0, sizeof(APP0));
    if (!(flags & LIMG_FLAG_JPG_OMIT_QUANT_TABLES)) write_quant_tables(w, tables, quant);

    put_u16(w, 0xFFC0);                     /* baseline sequential */
    put_u16(w, (uint32_t)(8 + 3 * s->components));
    limgi_put_byte(w, 8);
    put_u16(w, (uint32_t)s->height);
    put_u16(w, (uint32_t)s->width);
    limgi_put_byte(w, (uint8_t)s->components);
    for (int c = 0; c < s->components; c++) {
        limgi_put_byte(w, (uint8_t)(c + 1));
        limgi_put_byte(w, c == 0 ? (uint8_t)(s->luma_x << 4 | s->luma_y) : 0x11);
        limgi_put_byte(w, c != 0);
    }

    if (!(flags & LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES)) write_huffman_tables(w, tables, spec);

    put_u16(w, 0xFFDA);
    put_u16(w, (uint32_t)(6 + 2 * s->components));
    limgi_put_byte(w, (uint8_t)s->components);
    for (int c = 0; c < s->components; c++) {
        limgi_put_byte(w, (uint8_t)(c + 1));
        limgi_put_byte(w, c == 0 ? 0x00 : 0x11);
    }
    limgi_put_byte(w, 0);
    limgi_put_byte(w, 63);
    limgi_put_byte(w, 0);
}

/* ========== Blocks ========== */

static inline int32_t clamp_level(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

static void encode_block(limg_stream_t *s, const int32_t samples[64], int component)
{
    int32_t coeffs[64], levels[64];

    s->dct(samples, coeffs);
    limgi_quantize_reciprocal(coeffs, s->reciprocal[component != 0], s->coefficients, levels);
    levels[0] = clamp_level(levels[0], LIMGI_DC_MIN, LIMGI_DC_MAX);
    for (int i = 1; i < 64; i++) levels[i] = clamp_level(levels[i], -LIMGI_AC_MAX, LIMGI_AC_MAX);
    limgi_encode_levels(&s->entropy, levels, component);
}

/* Encodes one row of MCUs. Missing rows and columns replicate the edge. */
static void encode_strip(limg_stream_t *s, const uint8_t *pixels, size_t stride, int32_t rows)
{
    limgi_source_t source = {pixels, stride, s->width, rows, s->format};
    int32_t mcus = codec_ceil_div_pos(s->width, 8 * s->luma_x);
    int32_t block[64], cr[64];

    for (int32_t m = 0; m < mcus && s->entropy.writer.error == LIMG_SUCCESS; m++) {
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
    if (s->error == LIMG_SUCCESS) s->error = s->entropy.writer.error;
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
    int step_x, step_y, components;

    if (!params || limg_row_bytes(width, format) == 0 || height <= 0) return 0;
    if (width > JFIF_MAX_DIMENSION || height > JFIF_MAX_DIMENSION) return 0;
    if (!limgi_valid_subsampling_option(params->subsampling)) return 0;
    components = limgi_is_gray(format, params->subsampling) ? 1 : 3;
    step_x = components == 1 ? 1 : limgi_chroma_step_x(params->subsampling);
    step_y = components == 1 ? 1 : limgi_chroma_step_y(params->subsampling);
    mcus = (uint64_t)codec_ceil_div_pos(width, 8 * step_x) *
           (uint64_t)codec_ceil_div_pos(height, 8 * step_y);
    blocks = mcus * (uint64_t)(step_x * step_y + components - 1);
    total = MAX_HEADER_BYTES + blocks * MAX_BLOCK_BYTES;
    return total <= SIZE_MAX ? (size_t)total : 0;
}

/* Tables of a file, as its DQT and DHT segments declare them. */
static limg_error_t prepare_tables(const limg_params_t *params, int32_t quant[2][64],
                                   limgi_huffman_spec_t spec[2][2])
{
    float quality;
    limg_error_t error = limgi_read_quality(params, &quality);
    if (error != LIMG_SUCCESS) return error;

    limgi_plain_steps(params->tables, quality, quant);
    for (int t = 0; t < 2; t++) {
        for (int i = 0; i < 64; i++) {
            if (quant[t][i] > 255) quant[t][i] = 255;   /* baseline DQT is 8-bit */
            if (params->flags & LIMG_FLAG_SKIP_QUANTIZATION) quant[t][i] = 1;
        }
    }
    limgi_standard_huffman(spec);
    return LIMG_SUCCESS;
}

/* Tables are too large for the stack of a small FreeRTOS task. */
typedef struct {
    int32_t quant[2][64];
    limgi_huffman_spec_t spec[2][2];
} file_tables_t;

/* frequency: NULL to write the file; otherwise the symbols are only counted,
 * or, if counted is set, used to build the tables of the file. */
static limg_error_t open_stream(int32_t width, int32_t height, limg_format_t format,
                                const limg_params_t *params, limg_write_fn write, void *context,
                                uint32_t (*frequency)[2][257], int counted, limg_stream_t **stream)
{
    file_tables_t *tables;
    limg_stream_t *s;
    limg_error_t error;

    if (!stream) return LIMG_ERROR_NULL_POINTER;
    *stream = NULL;
    if (!params || !write) return LIMG_ERROR_NULL_POINTER;
    if (width <= 0 || height <= 0 || width > JFIF_MAX_DIMENSION || height > JFIF_MAX_DIMENSION)
        return LIMG_ERROR_INVALID_DIMENSIONS;
    if (!limgi_valid_format(format)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_dct_method(params->dct_method) || params->dct_method == LIMG_DCT_IDENTITY)
        return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_forward_dct(params->dct_method)) return LIMG_ERROR_UNSUPPORTED;
    if (!limgi_valid_subsampling_option(params->subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_coefficients(params->coefficients)) return LIMG_ERROR_INVALID_QUALITY;

    s = (limg_stream_t *)codec_alloc_zero_small_bytes(sizeof(*s));
    tables = (file_tables_t *)CODEC_MALLOC_SMALL(sizeof(*tables));
    error = s && tables ? prepare_tables(params, tables->quant, tables->spec)
                        : LIMG_ERROR_ALLOCATION_FAILED;
    if (error != LIMG_SUCCESS) {
        CODEC_FREE(tables);
        CODEC_FREE(s);
        return error;
    }

    s->width = width;
    s->height = height;
    s->format = format;
    s->row_bytes = limg_row_bytes(width, format);
    s->components = limgi_is_gray(format, params->subsampling) ? 1 : 3;
    s->luma_x = s->components == 1 ? 1 : limgi_chroma_step_x(params->subsampling);
    s->luma_y = s->components == 1 ? 1 : limgi_chroma_step_y(params->subsampling);
    s->dct = limgi_forward_dct(params->dct_method);
    s->coefficients = params->coefficients ? params->coefficients : 64;
    s->entropy.writer.write = write;
    s->entropy.writer.context = context;
    s->entropy.writer.stuffing = 1;
    if (!counted) s->entropy.frequency = frequency;

    for (int t = 0; t < 2; t++) {
        limgi_quant_reciprocals(tables->quant[t], params->dct_method, s->reciprocal[t]);
        for (int ac = 0; ac < 2; ac++) {
            if (LIMG_ENABLE_OPTIMAL_HUFFMAN && counted) limgi_optimal_huffman(&tables->spec[ac][t], frequency[ac][t]);
            limgi_build_codes(&s->entropy.codes[ac][t], &tables->spec[ac][t]);
        }
    }
    if (!s->entropy.frequency)
        write_headers(s, params->flags, (const int32_t (*)[64])tables->quant,
                      (const limgi_huffman_spec_t (*)[2])tables->spec);
    CODEC_FREE(tables);
    *stream = s;
    return LIMG_SUCCESS;
}

limg_error_t limg_stream_open(int32_t width, int32_t height, limg_format_t format,
                              const limg_params_t *params, limg_write_fn write, void *context,
                              limg_stream_t **stream)
{
    if (stream) *stream = NULL;
    /* The tables come before the first block, and depend on the last. */
    if (params && (params->flags & LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN)) return LIMG_ERROR_UNSUPPORTED;
    return open_stream(width, height, format, params, write, context, NULL, 0, stream);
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
        limgi_finish_bits(&s->entropy.writer);
        put_u16(&s->entropy.writer, 0xFFD9);
        limgi_flush(&s->entropy.writer);
        s->error = s->entropy.writer.error;
    }
    error = s->error;
    CODEC_FREE(s->strip);
    CODEC_FREE(s);
    return error;
}

/* Runs a whole image through a stream that open_stream() returned. */
static limg_error_t encode_image(limg_stream_t *s, const limg_image_t *image)
{
    limg_stream_write_rows(s, image->data, image->stride, image->height);
    return s->error;
}

/* Counts the symbols, then writes the file with the best tables for them. */
static limg_error_t encode_optimized(const limg_image_t *image, const limg_params_t *params,
                                     limg_write_fn write, void *context)
{
    limg_stream_t *s = NULL;
    limg_error_t error;
    uint32_t (*frequency)[2][257] =
        (uint32_t (*)[2][257])codec_alloc_zero_small_bytes(sizeof(limgi_frequency_t));

    if (!frequency) return LIMG_ERROR_ALLOCATION_FAILED;
    for (int pass = 0; pass < 2; pass++) {
        error = open_stream(image->width, image->height, image->format, params,
                            write, context, frequency, pass, &s);
        if (error == LIMG_SUCCESS) error = encode_image(s, image);
        if (error != LIMG_SUCCESS || pass == 1) break;
        CODEC_FREE(s->strip);
        CODEC_FREE(s);
        s = NULL;
    }
    CODEC_FREE(frequency);
    if (!s) return error;
    return limg_stream_close(s);
}

limg_error_t limg_jfif_encode(const limg_image_t *image, const limg_params_t *params,
                              limg_write_fn write, void *context)
{
    limg_stream_t *s;
    limg_error_t error;

    if (!image || !image->data || !params) return LIMG_ERROR_NULL_POINTER;
    if (image->stride != 0 && image->stride < limg_row_bytes(image->width, image->format))
        return LIMG_ERROR_INVALID_DIMENSIONS;
    if (params->flags & LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN) {
        /* Nobody else could know the tables. */
        if (!LIMG_ENABLE_OPTIMAL_HUFFMAN || (params->flags & LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES))
            return LIMG_ERROR_UNSUPPORTED;
        return encode_optimized(image, params, write, context);
    }
    error = limg_stream_open(image->width, image->height, image->format, params,
                             write, context, &s);
    if (error != LIMG_SUCCESS) return error;
    encode_image(s, image);
    return limg_stream_close(s);        /* also reports a failed write_rows */
}

limg_error_t limg_jfif_write_tables(const limg_params_t *params, limg_write_fn write, void *context)
{
    struct { limgi_writer_t writer; file_tables_t tables; } *state;
    limg_error_t error;

    if (!params || !write) return LIMG_ERROR_NULL_POINTER;
    if (params->flags & LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN) return LIMG_ERROR_UNSUPPORTED;
    state = codec_alloc_zero_small_bytes(sizeof(*state));
    if (!state) return LIMG_ERROR_ALLOCATION_FAILED;

    error = prepare_tables(params, state->tables.quant, state->tables.spec);
    if (error == LIMG_SUCCESS) {
        state->writer.write = write;
        state->writer.context = context;
        put_u16(&state->writer, 0xFFD8);
        write_quant_tables(&state->writer, 2, (const int32_t (*)[64])state->tables.quant);
        write_huffman_tables(&state->writer, 2, (const limgi_huffman_spec_t (*)[2])state->tables.spec);
        put_u16(&state->writer, 0xFFD9);
        limgi_flush(&state->writer);
        error = state->writer.error;
    }
    CODEC_FREE(state);
    return error;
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
