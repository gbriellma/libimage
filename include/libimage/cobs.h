/**
 * @file cobs.h
 * @brief Byte stuffing for serial links
 */

#ifndef LIMG_COBS_H
#define LIMG_COBS_H

#include "libimage/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ======================== COBS framing ========================
 *
 * Consistent Overhead Byte Stuffing: eliminates 0x00 from payload,
 * allowing 0x00 as unambiguous frame delimiter on UART.
 *
 * These helpers operate only on the COBS body.
 * Adding/removing 0x00 delimiters on the wire is the caller's responsibility.
 *
 * COBS overhead: max 1 byte per 254 input bytes (~0.4%).
 */
LIMG_API int32_t limg_cobs_encode(const uint8_t *input, int32_t input_len,
                         uint8_t *output, int32_t max_len);
LIMG_API int32_t limg_cobs_decode(const uint8_t *input, int32_t input_len,
                         uint8_t *output, int32_t max_len);

/* Max COBS overhead for a given input length */
#define LIMG_COBS_MAX_ENCODED_LEN(n) ((n) + ((n) / 254) + 1)

#ifdef __cplusplus
}
#endif

#endif /* LIMG_COBS_H */
