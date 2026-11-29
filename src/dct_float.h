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
                                      int inverse, int round_intermediate)
{
    float temp[64], x[8], y[8];
    int stride = inverse ? 8 : 1;
    int step = inverse ? 1 : 8;
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) x[j] = (float)in[i*step + j*stride];
        transform(x, y);
        for (int j = 0; j < 8; ++j)
            temp[i*step + j*stride] = round_intermediate ? roundf(y[j]) : y[j];
    }
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) x[j] = temp[i*stride + j*step];
        transform(x, y);
        for (int j = 0; j < 8; ++j) out[i*stride + j*step] = (int32_t)roundf(y[j] * scale);
    }
}

#endif
