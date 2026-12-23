/* frame_v4.c - Self-describing frame with CRC-32; layout in libimage.h */

#include "../include/libimage.h"
#include "../include/internal.h"

#define FRAME_V4_VERSION 4u
#define FRAME_V4_FLAGS   (LIMG_FLAG_SKIP_QUANTIZATION | LIMG_FLAG_LEGACY_DECODE)
#define CRC_OFFSET       (LIMG_FRAME_V4_HEADER_SIZE - 4)
#define MIN_BLOCK_BYTES  5u     /* DC and end-of-block marker */
#define MAX_BLOCK_BYTES  191u   /* DC and 63 levels */

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* CRC-32 of IEEE 802.3, four bits at a time: a 64-byte table instead of 1 KB. */
static uint32_t crc32_ieee(const uint8_t *data, size_t length)
{
    static const uint32_t TABLE[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; i++) {
        crc = TABLE[(crc ^ data[i]) & 15u] ^ (crc >> 4);
        crc = TABLE[(crc ^ (uint32_t)(data[i] >> 4)) & 15u] ^ (crc >> 4);
    }
    return ~crc;
}

/* Shared by both directions, so that the encoder never writes a frame that the
 * decoder refuses. */
static limg_error_t validate(int32_t width, int32_t height, float quality, int method,
                             int colorspace, int subsampling, int32_t *luma, int32_t *chroma)
{
    if (!limgi_valid_dct_method(method)) return LIMG_ERROR_INVALID_METHOD;
    if (!limgi_valid_colorspace(colorspace)) return LIMG_ERROR_INVALID_COLORSPACE;
    if (!limgi_valid_subsampling(subsampling)) return LIMG_ERROR_INVALID_SUBSAMPLING;
    if (!limgi_valid_quality_factor(quality)) return LIMG_ERROR_INVALID_QUALITY;
    if (!codec_compute_block_geometry(width, height, (limg_colorspace_t)colorspace,
                                      (limg_subsampling_t)subsampling, NULL, NULL, luma, chroma))
        return LIMG_ERROR_INVALID_DIMENSIONS;
    return LIMG_SUCCESS;
}

size_t limg_frame_max_size(const limg_compressed_t *comp)
{
    int32_t luma, chroma;
    uint64_t total;
    if (!comp || validate(comp->width, comp->height, comp->quality_factor, comp->dct_method,
                          comp->colorspace, comp->subsampling, &luma, &chroma) != LIMG_SUCCESS)
        return 0;
    total = LIMG_FRAME_V4_OVERHEAD + MAX_BLOCK_BYTES * ((uint64_t)luma + 2u * (uint64_t)chroma);
    return total <= LIMG_FRAME_MAX_PAYLOAD_BYTES ? (size_t)total : 0;
}

limg_error_t limg_frame_v4_encode(const limg_compressed_t *comp,
                                  uint8_t *out, size_t capacity, size_t *length)
{
    int32_t luma, chroma, payload;
    uint32_t quality;
    limg_error_t error;

    if (!comp || !out || !length) return LIMG_ERROR_NULL_POINTER;
    *length = 0;
    if (!comp->y_quantized) return LIMG_ERROR_NULL_POINTER;
    if (comp->has_tables) return LIMG_ERROR_UNSUPPORTED;
    error = validate(comp->width, comp->height, comp->quality_factor, comp->dct_method,
                     comp->colorspace, comp->subsampling, &luma, &chroma);
    if (error != LIMG_SUCCESS) return error;
    if (comp->num_blocks_y != luma || comp->num_blocks_chroma != chroma)
        return LIMG_ERROR_INVALID_FRAME;
    if (chroma > 0 && (!comp->cb_quantized || !comp->cr_quantized))
        return LIMG_ERROR_NULL_POINTER;
    if (capacity <= LIMG_FRAME_V4_OVERHEAD) return LIMG_ERROR_BUFFER_TOO_SMALL;

    capacity -= LIMG_FRAME_V4_OVERHEAD;
    if (capacity > LIMG_FRAME_MAX_PAYLOAD_BYTES) capacity = LIMG_FRAME_MAX_PAYLOAD_BYTES;
    payload = limg_frame_payload_encode(comp, out + LIMG_FRAME_V4_HEADER_SIZE, (int32_t)capacity);
    if (payload < 0) {
        /* With this much room, what failed was a level beyond int16. */
        uint64_t largest = MAX_BLOCK_BYTES * ((uint64_t)luma + 2u * (uint64_t)chroma);
        return capacity < largest ? LIMG_ERROR_BUFFER_TOO_SMALL : LIMG_ERROR_INVALID_FRAME;
    }

    memcpy(&quality, &comp->quality_factor, sizeof(quality));
    out[0] = LIMG_FRAME_MAGIC;
    out[1] = FRAME_V4_VERSION;
    put_u32(out + 2, (uint32_t)payload);
    put_u32(out + 6, (uint32_t)comp->width);
    put_u32(out + 10, (uint32_t)comp->height);
    put_u32(out + 14, quality);
    out[18] = (uint8_t)comp->dct_method;
    out[19] = (uint8_t)comp->colorspace;
    out[20] = (uint8_t)comp->subsampling;
    out[21] = (uint8_t)(comp->flags & FRAME_V4_FLAGS);
    put_u32(out + CRC_OFFSET, crc32_ieee(out, CRC_OFFSET));
    put_u32(out + LIMG_FRAME_V4_HEADER_SIZE + payload,
            crc32_ieee(out + LIMG_FRAME_V4_HEADER_SIZE, (size_t)payload));
    *length = (size_t)payload + LIMG_FRAME_V4_OVERHEAD;
    return LIMG_SUCCESS;
}

limg_error_t limg_frame_v4_info(const uint8_t *in, size_t length, limg_frame_info_t *info)
{
    uint32_t payload, width, height, quality_bits;
    int32_t luma, chroma;
    float quality;
    limg_error_t error;

    if (!in || !info) return LIMG_ERROR_NULL_POINTER;
    if (length < LIMG_FRAME_V4_HEADER_SIZE) return LIMG_ERROR_INVALID_FRAME;
    if (in[0] != LIMG_FRAME_MAGIC || in[1] != FRAME_V4_VERSION) return LIMG_ERROR_INVALID_FRAME;
    if (get_u32(in + CRC_OFFSET) != crc32_ieee(in, CRC_OFFSET)) return LIMG_ERROR_CHECKSUM;

    payload = get_u32(in + 2);
    width = get_u32(in + 6);
    height = get_u32(in + 10);
    quality_bits = get_u32(in + 14);
    memcpy(&quality, &quality_bits, sizeof(quality));

    if (width > INT32_MAX || height > INT32_MAX) return LIMG_ERROR_INVALID_DIMENSIONS;
    error = validate((int32_t)width, (int32_t)height, quality, in[18], in[19], in[20],
                     &luma, &chroma);
    if (error != LIMG_SUCCESS) return error;
    if (in[21] & ~FRAME_V4_FLAGS) return LIMG_ERROR_INVALID_FRAME;
    /* The size of the decoded data stays proportional to the bytes received. */
    if (payload > LIMG_FRAME_MAX_PAYLOAD_BYTES - LIMG_FRAME_V4_OVERHEAD ||
            payload < MIN_BLOCK_BYTES * ((uint64_t)luma + 2u * (uint64_t)chroma))
        return LIMG_ERROR_INVALID_FRAME;

    info->width = (int32_t)width;
    info->height = (int32_t)height;
    info->quality_factor = quality;
    info->dct_method = (limg_dct_method_t)in[18];
    info->colorspace = (limg_colorspace_t)in[19];
    info->subsampling = (limg_subsampling_t)in[20];
    info->flags = in[21];
    info->payload_size = payload;
    info->frame_size = (size_t)payload + LIMG_FRAME_V4_OVERHEAD;
    return LIMG_SUCCESS;
}

limg_error_t limg_frame_v4_decode(const uint8_t *in, size_t length, limg_compressed_t **comp)
{
    limg_frame_info_t info;
    const uint8_t *payload;
    limg_compressed_t *result;
    limg_error_t error;

    if (!comp) return LIMG_ERROR_NULL_POINTER;
    *comp = NULL;
    error = limg_frame_v4_info(in, length, &info);
    if (error != LIMG_SUCCESS) return error;
    if (length < info.frame_size) return LIMG_ERROR_INVALID_FRAME;

    payload = in + LIMG_FRAME_V4_HEADER_SIZE;
    if (get_u32(payload + info.payload_size) != crc32_ieee(payload, info.payload_size))
        return LIMG_ERROR_CHECKSUM;

    result = limg_frame_alloc_compressed(info.width, info.height, info.subsampling, info.colorspace);
    if (!result) return LIMG_ERROR_ALLOCATION_FAILED;
    result->quality_factor = info.quality_factor;
    result->dct_method = info.dct_method;
    result->flags = info.flags;
    if (limg_frame_payload_decode(payload, (int32_t)info.payload_size, result) !=
            (int32_t)info.payload_size) {
        limg_free_compressed(result);
        return LIMG_ERROR_INVALID_FRAME;
    }
    *comp = result;
    return LIMG_SUCCESS;
}
