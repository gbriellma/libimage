/* profile.h - Time that the encoder and the decoder spend in the transforms */

#ifndef LIMG_PROFILE_H
#define LIMG_PROFILE_H

#include "core/internal.h"

#if LIMG_ENABLE_PROFILING
static inline void codec_profile_add(uint32_t *elapsed_us, uint32_t *calls,
                              int64_t t0, int64_t t1)
{
    uint64_t sum;

    if (!elapsed_us || !calls) return;
    if (t1 > t0) {
        sum = (uint64_t)*elapsed_us + (uint64_t)(t1 - t0);
        *elapsed_us = (sum > UINT32_MAX) ? UINT32_MAX : (uint32_t)sum;
    }
    if (*calls < UINT32_MAX) {
        (*calls)++;
    }
}

static inline void codec_profile_dct_call(limgi_kernel_t dct_func,
                                   const int32_t *input, int32_t *output,
                                   limg_compressed_t *profile)
{
    int64_t t0 = codec_time_us();
    dct_func(input, output);
    codec_profile_add(&profile->dct_kernel_us, &profile->dct_kernel_calls,
                      t0, codec_time_us());
}

static inline void codec_profile_idct_call(limgi_kernel_t idct_func,
                                    const int32_t *input, int32_t *output,
                                    limg_compressed_t *profile)
{
    int64_t t0 = codec_time_us();
    idct_func(input, output);
    codec_profile_add(&profile->idct_kernel_us, &profile->idct_kernel_calls,
                      t0, codec_time_us());
}
#else
#define codec_profile_dct_call(kernel, in, out, profile)  ((void)(profile), (kernel)((in), (out)))
#define codec_profile_idct_call(kernel, in, out, profile) ((void)(profile), (kernel)((in), (out)))
#endif

#endif /* LIMG_PROFILE_H */
