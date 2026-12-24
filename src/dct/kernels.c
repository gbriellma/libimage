/* kernels.c - The transform of each method, or NULL if this build leaves it out */

#include "core/internal.h"

limgi_kernel_t limgi_forward_dct(limg_dct_method_t method)
{
    switch (method) {
#if LIMG_ENABLE_LOEFFLER
        case LIMG_DCT_LOEFFLER:    return limgi_dct_loeffler_2d;
#endif
#if LIMG_ENABLE_MATRIX
        case LIMG_DCT_MATRIX:      return limgi_dct_matrix_2d;
#endif
#if LIMG_ENABLE_RDCT
        case LIMG_DCT_RDCT:        return limgi_dct_rdct_2d;
#endif
#if LIMG_ENABLE_SILVEIRA
        case LIMG_DCT_SILVEIRA_J3: return limgi_dct_silveira_j3_2d;
        case LIMG_DCT_SILVEIRA_J7: return limgi_dct_silveira_j7_2d;
#endif
#if LIMG_ENABLE_IDENTITY
        case LIMG_DCT_IDENTITY:    return limgi_dct_identity_2d;
#endif
        default:                   return NULL;
    }
}

#if LIMG_ENABLE_LEGACY
#define INVERSE(name) (legacy ? limgi_idct_##name##_legacy_2d : limgi_idct_##name##_2d)
#else
#define INVERSE(name) (legacy ? NULL : limgi_idct_##name##_2d)
#endif

limgi_kernel_t limgi_inverse_dct(limg_dct_method_t method, int legacy)
{
    (void)legacy;       /* unused if no transform is included */
    switch (method) {
#if LIMG_ENABLE_LOEFFLER
        case LIMG_DCT_LOEFFLER:    return INVERSE(loeffler);
#endif
#if LIMG_ENABLE_MATRIX
        case LIMG_DCT_MATRIX:      return INVERSE(matrix);
#endif
#if LIMG_ENABLE_RDCT
        case LIMG_DCT_RDCT:        return INVERSE(rdct);
#endif
#if LIMG_ENABLE_SILVEIRA
        case LIMG_DCT_SILVEIRA_J3: return INVERSE(silveira_j3);
        case LIMG_DCT_SILVEIRA_J7: return INVERSE(silveira_j7);
#endif
#if LIMG_ENABLE_IDENTITY
        case LIMG_DCT_IDENTITY:    return limgi_idct_identity_2d;
#endif
        default:                   return NULL;
    }
}
