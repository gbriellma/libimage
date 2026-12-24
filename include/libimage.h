/**
 * @file libimage.h
 * @brief Canonical JPEG-like codec API
 * @version 3.0.0
 *
 * Arithmetic regime:
 *  - public samples, coefficients, quantization, RLE and approximate DCTs use int32
 *  - Loeffler and Matrix DCTs use float internally and round back to int32
 *  - SCALE_CONST = 8192 (2^13) is kept for quantization/norm correction
 *  - flags-based params
 *  - block-based pipeline
 *  - grayscale fast path
 *  - 4:4:4 / 4:2:2 / 4:2:0 support
 *  - versioned frame header for experimental transport
 */

#ifndef LIBIMAGE_H
#define LIBIMAGE_H

#include "libimage/types.h"
#include "libimage/codec.h"
#include "libimage/jfif.h"
#include "libimage/frame.h"
#include "libimage/cobs.h"
#include "libimage/lora.h"

#endif /* LIBIMAGE_H */
