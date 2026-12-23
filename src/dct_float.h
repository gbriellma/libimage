#ifndef DCT_FLOAT_H
#define DCT_FLOAT_H

#include "../include/internal.h"

typedef void (*float_transform_1d)(const float *, float *);

static inline void transform_float_1d(const int32_t *in, int32_t *out,
                                      float_transform_1d transform, float scale)
{
    float x[8], y[8];
    for (int i = 0; i < 8; ++i) x[i] = (float)in[i];
    transform(x, y);
    for (int i = 0; i < 8; ++i) out[i] = (int32_t)roundf(y[i] * scale);
}

static inline void transform_float_2d(const int32_t *in, int32_t *out,
                                      float_transform_1d transform, float scale,
                                      int inverse)
{
    float temp[64], x[8], y[8];
    int stride = inverse ? 8 : 1;
    int step = inverse ? 1 : 8;
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) x[j] = (float)in[i*step + j*stride];
        transform(x, y);
        for (int j = 0; j < 8; ++j) temp[i*step + j*stride] = y[j];
    }
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) x[j] = temp[i*stride + j*step];
        transform(x, y);
        for (int j = 0; j < 8; ++j) out[i*stride + j*step] = (int32_t)roundf(y[j] * scale);
    }
}

/* Decoder of frames v1 and v2, which rounded between the two passes. */
static inline void inverse_float_legacy_2d(const int32_t *in, int32_t *out,
                                           float_transform_1d transform)
{
    int32_t temp[64], x[8], y[8];
    for (int c = 0; c < 8; ++c) {
        for (int r = 0; r < 8; ++r) x[r] = in[r*8 + c];
        transform_float_1d(x, y, transform, 1.0f);
        for (int r = 0; r < 8; ++r) temp[r*8 + c] = y[r];
    }
    for (int r = 0; r < 8; ++r)
        transform_float_1d(temp + r*8, out + r*8, transform, 1.0f);
}

#endif
