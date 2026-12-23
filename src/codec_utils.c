/* codec_utils.c - Shared utility functions for the canonical int32 codec.
 *
 * Contains: limg_free_compressed, limg_free_image, limg_version,
 *           limg_error_string.
 */

#include "../include/libimage.h"
#include "../include/internal.h"
#include <stdio.h>

void limg_free_compressed(limg_compressed_t *compressed) {
    if (compressed) {
        CODEC_FREE(compressed->y_coeffs);
        CODEC_FREE(compressed->y_quantized);
        CODEC_FREE(compressed->cb_coeffs);
        CODEC_FREE(compressed->cb_quantized);
        CODEC_FREE(compressed->cr_coeffs);
        CODEC_FREE(compressed->cr_quantized);
        CODEC_FREE(compressed);
    }
}

void limg_free_image(limg_image_t *image) {
    if (image) {
        CODEC_FREE(image->data);
        CODEC_FREE(image);
    }
}

/* Thread-safe: compile-time string literal, no static buffer */
const char* limg_version(void) {
#define STRINGIFY_(x) #x
#define STRINGIFY(x)  STRINGIFY_(x)
    return STRINGIFY(LIMG_VERSION_MAJOR) "."
           STRINGIFY(LIMG_VERSION_MINOR) "."
           STRINGIFY(LIMG_VERSION_PATCH);
#undef STRINGIFY
#undef STRINGIFY_
}

const char* limg_error_string(limg_error_t error) {
    switch (error) {
        case LIMG_SUCCESS:                  return "Success";
        case LIMG_ERROR_NULL_POINTER:       return "Null pointer";
        case LIMG_ERROR_INVALID_DIMENSIONS: return "Invalid dimensions";
        case LIMG_ERROR_ALLOCATION_FAILED:  return "Allocation failed";
        case LIMG_ERROR_INVALID_METHOD:     return "Invalid DCT method";
        case LIMG_ERROR_INVALID_COLORSPACE: return "Invalid colorspace";
        case LIMG_ERROR_INVALID_FRAME:      return "Invalid frame";
        case LIMG_ERROR_BUFFER_TOO_SMALL:   return "Buffer too small";
        case LIMG_ERROR_INVALID_SUBSAMPLING:return "Invalid subsampling";
        case LIMG_ERROR_INVALID_QUALITY:    return "Invalid quality factor";
        case LIMG_ERROR_WRITE_FAILED:       return "Write failed";
        case LIMG_ERROR_INCOMPLETE_IMAGE:   return "Incomplete image";
        case LIMG_ERROR_CHECKSUM:           return "Checksum mismatch";
        case LIMG_ERROR_UNSUPPORTED:        return "Option not supported in this combination or build";
        default:                            return "Unknown error";
    }
}
