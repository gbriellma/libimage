/**
 * @file fuzz.c
 * @brief Hostile input for every decoder, and odd parameters for the encoder.
 *
 * One entry point, LLVMFuzzerTestOneInput, used in two ways:
 *  - `make fuzz-clang` lets libFuzzer look for new paths (needs clang);
 *  - `make fuzz` runs the mutations of the main() below, with any compiler.
 * Run both with sanitizers, or most errors go unnoticed.
 */

#include "libimage.h"
#include "core/internal.h"

#include <stdio.h>
#include <time.h>

#define REQUIRE(cond)                                                    \
    do {                                                                 \
        if (!(cond)) {                                                   \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            abort();                                                     \
        }                                                                \
    } while (0)

enum { TARGET_FRAME, TARGET_MINIMAL, TARGET_PAYLOAD, TARGET_BYTES, TARGET_ENCODER, TARGET_LORA, TARGET_LINK, TARGET_FEED, TARGETS };

/* A copy with nothing after it, so that ASan sees any read past the end. */
static uint8_t *exact_copy(const uint8_t *data, size_t size)
{
    uint8_t *copy = malloc(size ? size : 1);
    REQUIRE(copy);
    if (size) memcpy(copy, data, size);
    return copy;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = ~0u;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = crc & 1 ? crc >> 1 ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i));
}

/* Checksums would hide the decoder from the fuzzer, so they are corrected. */
static void seal(uint8_t *frame, size_t size)
{
    if (size < LIMG_FRAME_V4_HEADER_SIZE) return;
    uint64_t payload = (uint64_t)frame[2] << 24 | frame[3] << 16 | frame[4] << 8 | frame[5];
    put_u32(frame + 22, crc32(frame, 22));
    if (LIMG_FRAME_V4_HEADER_SIZE + payload + 4 <= size)
        put_u32(frame + LIMG_FRAME_V4_HEADER_SIZE + payload,
                crc32(frame + LIMG_FRAME_V4_HEADER_SIZE, (size_t)payload));
}

static void decompress(limg_compressed_t *comp)
{
    limg_image_t *image = NULL;
    /* A long thin image is valid, but only wastes time here. */
    if (limg_decoded_size(comp) > 1u << 22) return;
    if (limg_decompress(comp, &image) == LIMG_SUCCESS)
        REQUIRE(image->width == comp->width && image->height == comp->height);
    else REQUIRE(image == NULL);
    limg_free_image(image);
}

static void fuzz_frame(uint8_t *data, size_t size)
{
    limg_quant_tables_t tables;
    limg_compressed_t *comp = NULL;
    limg_standard_tables(&tables);
    seal(data, size);
    if (limg_frame_decode(data, size, &tables, &comp) != LIMG_SUCCESS) {
        REQUIRE(comp == NULL);
        return;
    }
    decompress(comp);
    limg_free_compressed(comp);
}

static void fuzz_known_context(uint8_t *data, size_t size, int minimal)
{
    if (size < 6) return;
    limg_compressed_t *comp = limg_frame_alloc_compressed(1 + data[0] % 48, 1 + data[1] % 48,
        (limg_subsampling_t)(data[2] % 3), (limg_colorspace_t)(data[3] & 1));
    REQUIRE(comp);
    comp->quality_factor = (float)(1 + data[4]) / 8.0f;
    comp->dct_method = (limg_dct_method_t)(data[5] % 6);
    comp->flags = data[5] & 0x80 ? LIMG_FLAG_SKIP_QUANTIZATION : 0;

    uint8_t *in = exact_copy(data + 6, size - 6);
    int32_t used = minimal
        ? limg_frame_minimal_decode(in, (int32_t)(size - 6), comp)
        : limg_frame_payload_decode(in, (int32_t)(size - 6), data[5] & 0x40 ? LIMG_FRAME_HUFFMAN : 0, comp);
    if (used >= 0) {
        REQUIRE((size_t)used == size - 6);
        decompress(comp);
    }
    free(in);
    limg_free_compressed(comp);
}

static void fuzz_bytes(const uint8_t *data, size_t size)
{
    int32_t n = (int32_t)size, capacity = LIMG_COBS_MAX_ENCODED_LEN(n) + 1;
    uint8_t *encoded = malloc((size_t)capacity), *decoded = malloc((size_t)capacity);
    REQUIRE(encoded && decoded);
    int32_t length = limg_cobs_encode(data, n, encoded, capacity);
    if (n > 0) {
        REQUIRE(length > 0 && !memchr(encoded, 0, (size_t)length));
        REQUIRE(limg_cobs_decode(encoded, length, decoded, capacity) == n && memcmp(decoded, data, size) == 0);
    }
    limg_cobs_decode(data, n, decoded, n / 2);
    limg_cobs_decode(data, n, decoded, capacity);
    free(encoded);
    free(decoded);
}

/* The first 13 bytes are the parameters and the rest, repeated, the pixels. */
static void fuzz_encoder(const uint8_t *data, size_t size)
{
    if (size < 14) return;
    limg_quant_tables_t tables;
    limg_image_t image = {.width = 1 + data[0] % 40, .height = 1 + data[1] % 40, .format = (limg_format_t)(data[2] % 6)};
    limg_params_t params = {.quality_factor = (float)(1 + data[3]) / 8.0f, .quality = data[4] % 101,
                            .dct_method = (limg_dct_method_t)(data[5] % 6), .subsampling = (limg_subsampling_t)(data[6] % 4),
                            .coefficients = data[7] % 65, .flags = data[8] & 0xF9u};
    size_t row = limg_row_bytes(image.width, image.format), needed, length = 0;
    image.stride = row + data[9] % 5;
    needed = image.stride * (size_t)(image.height - 1) + row;
    image.data = malloc(needed);
    REQUIRE(image.data);
    for (size_t i = 0; i < needed; i++) image.data[i] = data[13 + i % (size - 13)];
    if (data[10] & 1) {
        for (int i = 0; i < 64; i++) {
            tables.luma[i] = data[13 + i % (int)(size - 13)] | 1;
            tables.chroma[i] = (uint8_t)(1 + data[11] / 2);
        }
        params.tables = &tables;
    }

    size_t capacity = limg_jfif_max_size(image.width, image.height, image.format, &params);
    uint8_t *file = malloc(capacity);
    REQUIRE(file);
    limg_error_t error = limg_jfif_encode_buffer(&image, &params, file, capacity, &length);
    REQUIRE(error == LIMG_SUCCESS || error == LIMG_ERROR_INVALID_METHOD || error == LIMG_ERROR_UNSUPPORTED);
    free(file);

    limg_compressed_t *comp = NULL, *back = NULL;
    REQUIRE(limg_compress(&image, &params, &comp) == LIMG_SUCCESS);
    capacity = limg_frame_max_size(comp);
    uint8_t *frame = malloc(capacity);
    REQUIRE(frame);
    uint32_t options = (uint32_t)(data[12] & 7) << 4;
    error = limg_frame_encode(comp, options, frame, capacity, &length);
    REQUIRE(error == LIMG_SUCCESS || (error == LIMG_ERROR_UNSUPPORTED && (options & LIMG_FRAME_HUFFMAN)));
    if (error == LIMG_SUCCESS) {
        REQUIRE(limg_frame_decode(frame, length, &tables, &back) == LIMG_SUCCESS);
        REQUIRE(memcmp(back->y_quantized, comp->y_quantized, (size_t)comp->num_blocks_y * 256) == 0);
        decompress(back);
        limg_free_compressed(back);
    }
    free(frame);
    free(image.data);
    limg_free_compressed(comp);
}

/* Two frames, the first one intra, after a byte with the options and two with the size of the first. */
static void fuzz_lora(const uint8_t *data, size_t size)
{
    static lora_codec_t *codecs[4];
    if (size < 4) return;
    lora_codec_t **codec = &codecs[data[0] & 3];
    if (!*codec) {
        lora_config_t config;
        lora_default_config(&config);
        if (data[0] & 1) config.tool[LORA_SPIN] = 4, config.tool[LORA_WIENER] = 1, config.tool[LORA_SIZES] = 7;
        if (data[0] & 2) config.tool[LORA_AREA] = 1, config.tool[LORA_MORE] = 0, config.tool[LORA_PLANE] = 1, config.tool[LORA_TAPS] = 6;
        *codec = lora_open(&config, 48, 32);
        REQUIRE(*codec);
    }
    size_t first = (size_t)(data[1] << 8 | data[2]) % (size - 2);
    uint8_t *a = exact_copy(data + 3, first), *b = exact_copy(data + 3 + first, size - 3 - first);
    lora_lost(*codec);
    lora_decode(*codec, a, (int)first, NULL);
    lora_decode(*codec, b, (int)(size - 3 - first), NULL);
    free(a);
    free(b);
}

/* Packets, each after a byte with its size, for both ends of the link. */
static void fuzz_link(const uint8_t *data, size_t size)
{
    lora_sender_t *sender = lora_sender_new();
    lora_receiver_t *receiver = lora_receiver_new();
    uint8_t packet[LORA_PACKET_MAX], reply[LORA_REPLY_SIZE], frame[LORA_FRAME_MAX];
    uint32_t clock = 0;
    int length;
    REQUIRE(sender && receiver);
    while (size > 1) {
        size_t n = data[0] < size ? data[0] : size - 1;
        uint8_t *copy = exact_copy(data + 1, n);
        lora_sender_write(sender, data + 1, (int)n);
        lora_action_t action = lora_sender_next(sender, clock += 30, packet, &length);
        REQUIRE(length >= 0 && length <= LORA_PACKET_MAX);
        if (action == LORA_ASK && !lora_sender_heard(sender, copy, (int)n)) lora_sender_silence(sender);
        lora_receiver_packet(receiver, copy, (int)n, reply);
        lora_receiver_frame(receiver, frame, sizeof(frame));
        free(copy);
        data += n + 1;
        size -= n + 1;
    }
    lora_sender_free(sender);
    lora_receiver_free(receiver);
}

static void fuzz_feed(const uint8_t *data, size_t size)
{
    if (size < 2) return;
    int w = 1 + data[0] % 48, h = 1 + data[1] % 48;
    uint8_t *in = exact_copy(data + 2, size - 2), *pixels = malloc((size_t)(w * h));
    REQUIRE(pixels);
    lora_feed_decode(in, (int)size - 2, pixels, w, h);
    free(in);
    free(pixels);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1 || size > 1 << 16) return 0;
    uint8_t *copy = exact_copy(data + 1, size - 1);
    switch (data[0] % TARGETS) {
        case TARGET_FRAME:   fuzz_frame(copy, size - 1); break;
        case TARGET_MINIMAL: fuzz_known_context(copy, size - 1, 1); break;
        case TARGET_PAYLOAD: fuzz_known_context(copy, size - 1, 0); break;
        case TARGET_BYTES:   fuzz_bytes(copy, size - 1); break;
        case TARGET_LORA:    fuzz_lora(copy, size - 1); break;
        case TARGET_LINK:    fuzz_link(copy, size - 1); break;
        case TARGET_FEED:    fuzz_feed(copy, size - 1); break;
        default:             fuzz_encoder(copy, size - 1); break;
    }
    free(copy);
    return 0;
}

#ifndef FUZZ_WITH_LIBFUZZER

static uint32_t g_seed;
static uint32_t next_random(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* A valid input for one target, to be damaged. Returns its size. */
static size_t make_input(int target, uint8_t *out, size_t capacity)
{
    uint8_t pixels[40 * 40 * 3], context[6];
    limg_compressed_t *comp = NULL;
    size_t length = 0;
    int noise = next_random() % 3;

    out[0] = (uint8_t)target;
    if (target == TARGET_LORA && noise) {       /* the default options are the ones of codec 0 */
        static uint8_t gray[48 * 32];
        lora_codec_t *codec = lora_open(NULL, 48, 32);
        REQUIRE(codec);
        out[1] = (uint8_t)next_random();
        length = 4;
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 48 * 32; i++) gray[i] = (uint8_t)(noise == 1 ? (i % 48 + k) * 5 : next_random());
            int n = lora_encode(codec, gray, 0, (float)(10 + next_random() % 60), out + length, (int)(capacity - length), NULL);
            REQUIRE(n > 0);
            if (!k) { out[2] = (uint8_t)(n >> 8); out[3] = (uint8_t)n; }
            length += (size_t)n;
        }
        lora_close(codec);
        return length;
    }
    if (target == TARGET_LINK && noise) {       /* packets in the right order */
        length = 1;
        for (int i = 0; i < 20; i++) {
            int n = 2 + (int)(next_random() % 100);
            out[length] = (uint8_t)n;
            for (int j = 1; j <= n; j++) out[length + (size_t)j] = (uint8_t)next_random();
            out[length + 1] = noise == 1 ? 0x51 : 0x60;
            out[length + 2] = (uint8_t)i;
            length += (size_t)n + 1;
        }
        return length;
    }
    if (target >= TARGET_BYTES) {
        length = 14 + next_random() % 600;
        for (size_t i = 1; i < length; i++) out[i] = (uint8_t)(noise ? next_random() : i / 3);
        return length;
    }
    for (size_t i = 0; i < sizeof(pixels); i++)
        pixels[i] = (uint8_t)(noise == 0 ? i / 7 : noise == 1 ? next_random() : (next_random() & 1) * 255);
    for (int i = 0; i < 6; i++) context[i] = (uint8_t)next_random();
    limg_image_t image = {.width = 1 + context[0] % 40, .height = 1 + context[1] % 40,
                          .format = (limg_format_t)(context[3] & 1), .data = pixels};
    limg_params_t params = {.quality_factor = (float)(1 + context[4]) / 8.0f,
                            .dct_method = (limg_dct_method_t)(context[5] % 6),
                            .subsampling = (limg_subsampling_t)(context[2] % 3)};
    REQUIRE(limg_compress(&image, &params, &comp) == LIMG_SUCCESS);
    if (target == TARGET_FRAME) {
        uint32_t options = (next_random() & 7) << 4;
        limg_standard_tables(&comp->tables);
        comp->has_tables = next_random() & 1;
        if (limg_frame_encode(comp, options, out + 1, capacity - 1, &length) != LIMG_SUCCESS) length = 0;
        length += 1;
    } else {
        int32_t n = target == TARGET_MINIMAL
            ? limg_frame_minimal_encode(comp, out + 7, (int32_t)capacity - 7)
            : limg_frame_payload_encode(comp, context[5] & 0x40 ? LIMG_FRAME_HUFFMAN : 0, out + 7, (int32_t)capacity - 7);
        context[0] = (uint8_t)(image.width - 1);
        context[1] = (uint8_t)(image.height - 1);
        memcpy(out + 1, context, 6);
        length = 7 + (size_t)(n > 0 ? n : 0);
    }
    limg_free_compressed(comp);
    return length;
}

int main(int argc, char **argv)
{
    static uint8_t input[1 << 16], damaged[1 << 16];
    int seconds = argc > 1 ? atoi(argv[1]) : 20;
    unsigned long runs = 0;
    time_t start = time(NULL);

    g_seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) : (uint32_t)start;
    if (g_seed == 0) g_seed = 1;
    printf("libimage fuzzing %s: %d s, seed %lu\n", limg_version(), seconds, (unsigned long)g_seed);
    while (time(NULL) - start < seconds) {
        size_t size = make_input((int)(next_random() % TARGETS), input, sizeof(input));
        LLVMFuzzerTestOneInput(input, size);
        for (int round = 0; round < 16; round++, runs++) {
            size_t length = size;
            memcpy(damaged, input, size);
            for (int edits = 1 + (int)(next_random() % 4); edits > 0; edits--) {
                /* Half of the edits fall on the header and the parameters. */
                size_t range = next_random() & 1 && size > 40 ? 40 : size;
                damaged[1 + next_random() % (range > 1 ? range - 1 : 1)] = (uint8_t)next_random();
            }
            if (next_random() % 8 == 0) length = 1 + next_random() % size;
            LLVMFuzzerTestOneInput(damaged, length);
        }
    }
    printf("[ok] %lu inputs\n", runs);
    return 0;
}
#endif
