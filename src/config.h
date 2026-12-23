/* config.h - Parts of the library that a build can leave out
 *
 * Everything is included by default. Define one of these as 0 when compiling
 * the library (in ESP-IDF, use menuconfig) to save flash. What is left out
 * returns LIMG_ERROR_UNSUPPORTED. Functions that the application never calls
 * need no switch: the linker already drops them.
 */

#ifndef LIMG_CONFIG_H
#define LIMG_CONFIG_H

/* Transforms */
#ifndef LIMG_ENABLE_LOEFFLER
#define LIMG_ENABLE_LOEFFLER 1
#endif
#ifndef LIMG_ENABLE_MATRIX
#define LIMG_ENABLE_MATRIX 1
#endif
#ifndef LIMG_ENABLE_RDCT
#define LIMG_ENABLE_RDCT 1
#endif
#ifndef LIMG_ENABLE_SILVEIRA
#define LIMG_ENABLE_SILVEIRA 1
#endif
#ifndef LIMG_ENABLE_IDENTITY
#define LIMG_ENABLE_IDENTITY 1
#endif

/* Decoding of data from frames v1 and v2, made before version 2.1 */
#ifndef LIMG_ENABLE_LEGACY
#define LIMG_ENABLE_LEGACY 1
#endif

/* LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN */
#ifndef LIMG_ENABLE_OPTIMAL_HUFFMAN
#define LIMG_ENABLE_OPTIMAL_HUFFMAN 1
#endif

/* The dct_kernel_* and idct_kernel_* counters, which read the clock twice per
 * block on ESP32. Left out, they stay at zero. */
#ifndef LIMG_ENABLE_PROFILING
#define LIMG_ENABLE_PROFILING 1
#endif

#endif /* LIMG_CONFIG_H */
