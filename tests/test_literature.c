/**
 * @file test_literature.c
 * @brief Conformance of libimage to the publications it implements.
 *
 * Expected values come from the publications, never from the library:
 *
 *   [LLM]  Loeffler, Ligtenberg, Moschytz, ICASSP 1989
 *   [CB]   Cintra, Bayer, IEEE Signal Processing Letters 18(10), 2011
 *   [SIL]  da Silveira et al., IEEE TCSVT 32(7), 2022 (arXiv:2206.00122)
 *   [T81]  ITU-T T.81 | ISO/IEC 10918-1
 *   [JFIF] JPEG File Interchange Format 1.02
 */

#include "libimage.h"
#include "core/internal.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static int g_failures = 0;

#define CHECK(cond, ...)                         \
    do {                                         \
        int ok_ = (cond);                        \
        printf("%s ", ok_ ? "[ok]" : "[FAIL]");  \
        printf(__VA_ARGS__);                     \
        printf("\n");                            \
        if (!ok_) g_failures++;                  \
    } while (0)

typedef void (*transform_2d)(const int32_t *, int32_t *);

typedef struct {
    const char *name;
    limg_dct_method_t id;
    transform_2d forward, inverse;
    int exact_dct;            /* the kernel is the DCT itself, not an approximation */
    double scale;             /* kernel output = scale * published matrix, per 1-D pass */
    double energy, mse, gain, efficiency;   /* [SIL] Table 2 */
} method_t;

static const method_t METHODS[] = {
    {"Loeffler",     LIMG_DCT_LOEFFLER,    limgi_dct_loeffler_2d,    limgi_idct_loeffler_2d,    1, 1, 0, 0, 0, 0},
    {"Matrix",       LIMG_DCT_MATRIX,      limgi_dct_matrix_2d,      limgi_idct_matrix_2d,      1, 1, 0, 0, 0, 0},
    {"RDCT",         LIMG_DCT_RDCT,        limgi_dct_rdct_2d,        limgi_idct_rdct_2d,        0, 1,
     1.7945, 0.0098, 8.1827, 87.4297},
    {"Silveira j=3", LIMG_DCT_SILVEIRA_J3, limgi_dct_silveira_j3_2d, limgi_idct_silveira_j3_2d, 0, 1,
     5.0493, 0.0246, 7.9207, 85.3793},
    {"Silveira j=7", LIMG_DCT_SILVEIRA_J7, limgi_dct_silveira_j7_2d, limgi_idct_silveira_j7_2d, 0, 2,
     2.1443, 0.0083, 8.4261, 89.1383},
};
#define NUM_METHODS ((int)(sizeof(METHODS) / sizeof(METHODS[0])))

/* Deterministic generator, so that failures reproduce on every platform. */
static uint32_t g_seed = 2463534242u;
static int32_t random_in(int32_t lo, int32_t hi)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return lo + (int32_t)(g_seed % (uint32_t)(hi - lo + 1));
}

/* ---------------------------- Reference matrices ------------------------ */

static void exact_dct(double c[8][8])
{
    for (int k = 0; k < 8; k++)
        for (int n = 0; n < 8; n++)
            c[k][n] = (k ? 0.5 : sqrt(0.125)) * cos(PI * k * (2 * n + 1) / 16.0);
}

/* T(a), [SIL] eq. (1) */
static void parametric_matrix(const double a[9], double t[8][8])
{
    const double m[8][8] = {
        {1, 1, 1, 1, 1, 1, 1, 1},
        {1, a[1], a[2], 0, 0, -a[2], -a[1], -1},
        {1, 0, 0, -1, -1, 0, 0, 1},
        {a[3], 0, -1, -a[4], a[4], 1, 0, -a[3]},
        {1, -1, -1, 1, 1, -1, -1, 1},
        {a[5], -1, 0, a[6], -a[6], 0, 1, -a[5]},
        {0, -1, 1, 0, 0, 1, -1, 0},
        {0, -a[7], a[8], -1, 1, -a[8], a[7], 0},
    };
    memcpy(t, m, sizeof(m));
}

/* The matrix each kernel must implement, before its internal scale. */
static void published_matrix(const method_t *m, double t[8][8])
{
    /* [SIL] Table 1; j=6 is the RDCT. Index 0 is unused. */
    static const double RDCT[9] = {0, 1, 1, 1, 1, 1, 1, 1, 1};
    static const double J3[9]   = {0, 1, 0, 0, 1, 1, 0, 0, 1};
    static const double J7[9]   = {0, 1, .5, .5, 1, 1, .5, .5, 1};

    if (m->exact_dct) exact_dct(t);
    else parametric_matrix(m->id == LIMG_DCT_RDCT ? RDCT :
                           m->id == LIMG_DCT_SILVEIRA_J3 ? J3 : J7, t);
}

/* ------------------------------- Transforms ----------------------------- */

static void test_forward_matches_matrix(const method_t *m)
{
    double t[8][8], worst = 0.0;
    published_matrix(m, t);

    for (int trial = 0; trial < 2000; trial++) {
        int32_t in[64], out[64];
        for (int i = 0; i < 64; i++) in[i] = random_in(-128, 127);
        m->forward(in, out);
        for (int u = 0; u < 8; u++)
            for (int v = 0; v < 8; v++) {
                double sum = 0.0;
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++) sum += t[u][y] * in[y * 8 + x] * t[v][x];
                worst = fmax(worst, fabs(out[u * 8 + v] - sum * m->scale * m->scale));
            }
    }
    /* Integer kernels are exact; float kernels round to the nearest integer. */
    CHECK(worst <= (m->exact_dct ? 0.501 : 1e-9),
          "%s: forward equals the published matrix (max error %.4f)", m->name, worst);
}

static void test_inverse_is_correctly_rounded(const method_t *m)
{
    double t[8][8], norm[8], worst = 0.0;
    published_matrix(m, t);
    for (int k = 0; k < 8; k++) {
        norm[k] = 0.0;
        for (int n = 0; n < 8; n++) norm[k] += t[k][n] * t[k][n];
        norm[k] *= m->scale;
    }

    for (int trial = 0; trial < 2000; trial++) {
        int32_t pixels[64], coeffs[64], out[64];
        for (int i = 0; i < 64; i++) pixels[i] = random_in(-128, 127);
        m->forward(pixels, coeffs);
        /* Perturb the spectrum the way quantization does. The step is coprime
         * to every row norm, so an intermediate rounding cannot hide. */
        for (int i = 0; i < 64; i++) coeffs[i] = coeffs[i] / 37 * 37;
        m->inverse(coeffs, out);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                double sum = 0.0;
                for (int u = 0; u < 8; u++)
                    for (int v = 0; v < 8; v++)
                        sum += t[u][y] / norm[u] * coeffs[u * 8 + v] * t[v][x] / norm[v];
                worst = fmax(worst, fabs(out[y * 8 + x] - sum));
            }
    }
    CHECK(worst <= 0.501,
          "%s: inverse rounds only once (max error %.4f)", m->name, worst);
}

/* Figures of merit of [SIL] Section 3, computed from the kernel's own output. */
static void test_figures_of_merit(const method_t *m)
{
    double c[8][8], h[8][8], r[8][8];
    double energy = 0.0, mse = 0.0, log_gain = 0.0, diagonal = 0.0, total = 0.0;

    if (m->exact_dct) return;
    exact_dct(c);

    for (int n = 0; n < 8; n++) {   /* Read the 1-D kernel through row 0. */
        int32_t in[64] = {0}, out[64];
        in[n] = 1;
        m->forward(in, out);
        for (int k = 0; k < 8; k++) h[k][n] = out[k];
    }
    for (int k = 0; k < 8; k++) {   /* Orthonormalize: C = S T, eq. (9). */
        double norm = 0.0;
        for (int n = 0; n < 8; n++) norm += h[k][n] * h[k][n];
        for (int n = 0; n < 8; n++) h[k][n] /= sqrt(norm);
    }
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++) {
            r[i][j] = 0.0;
            for (int p = 0; p < 8; p++)
                for (int q = 0; q < 8; q++) {
                    double rx = pow(0.95, abs(p - q));   /* AR(1), rho = 0.95 */
                    r[i][j] += h[i][p] * rx * h[j][q];
                    if (i == j)
                        mse += (c[i][p] - h[i][p]) * rx * (c[i][q] - h[i][q]) / 8.0;
                }
            energy += PI * (c[i][j] - h[i][j]) * (c[i][j] - h[i][j]);
            total += fabs(r[i][j]);
            if (i == j) {
                diagonal += fabs(r[i][j]);
                log_gain -= log10(r[i][j]) * 10.0 / 8.0;
            }
        }

    CHECK(fabs(energy - m->energy) < 1e-4 && fabs(mse - m->mse) < 1e-4,
          "%s: error energy %.4f and MSE %.4f match Table 2", m->name, energy, mse);
    /* Table 2 prints 7.9207 dB for j=3; the definition gives 7.9204 dB. */
    CHECK(fabs(log_gain - m->gain) < 5e-4 && fabs(100 * diagonal / total - m->efficiency) < 1e-4,
          "%s: coding gain %.4f and efficiency %.4f match Table 2",
          m->name, log_gain, 100 * diagonal / total);
}

/* ------------------------------- JPEG tables ---------------------------- */

static void test_jpeg_tables(void)
{
    /* [T81] Tables K.1 and K.2 */
    static const int K1[64] = {
        16, 11, 10, 16, 24, 40, 51, 61,     12, 12, 14, 19, 26, 58, 60, 55,
        14, 13, 16, 24, 40, 57, 69, 56,     14, 17, 22, 29, 51, 87, 80, 62,
        18, 22, 37, 56, 68, 109, 103, 77,   24, 35, 55, 64, 81, 104, 113, 92,
        49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99
    };
    static const int K2_CORNER[4][4] = {
        {17, 18, 24, 47}, {18, 21, 26, 66}, {24, 26, 56, 99}, {47, 66, 99, 99}
    };
    int tables = 1, zigzag = 1, x = 0, y = 0;

    for (int i = 0; i < 64; i++) {
        int k2 = (i / 8 < 4 && i % 8 < 4) ? K2_CORNER[i / 8][i % 8] : 99;
        if (limgi_Q50_LUMA[i] != K1[i] || limgi_Q50_CHROMA[i] != k2) tables = 0;
    }
    CHECK(tables, "quantization tables equal T.81 K.1 and K.2");

    for (int i = 0; i < 64; i++) {   /* Walk the diagonals of [T81] Figure A.6. */
        if (limgi_ZIGZAG_SCAN[i] != y * 8 + x || limgi_ZIGZAG_ORDER[y * 8 + x] != i) zigzag = 0;
        if ((x + y) % 2 == 0) {
            if (x == 7) y++;
            else if (y == 0) x++;
            else { x++; y--; }
        } else {
            if (y == 7) x++;
            else if (x == 0) y++;
            else { x--; y++; }
        }
    }
    CHECK(zigzag, "zig-zag scan follows T.81 Figure A.6");
}

/* ---------------------------------- Color ------------------------------- */

static void test_color_conversion(void)
{
    double worst = 0.0;
    int32_t lo = 0, hi = 0;

    for (int r = 0; r < 256; r += 5)
        for (int g = 0; g < 256; g += 5)
            for (int b = 0; b < 256; b += 5) {
                int32_t y, cb, cr;
                limgi_rgb_to_ycbcr((uint8_t)r, (uint8_t)g, (uint8_t)b, &y, &cb, &cr);
                double ey  = 0.299 * r + 0.587 * g + 0.114 * b - 128;
                double ecb = -0.168736 * r - 0.331264 * g + 0.5 * b;
                double ecr = 0.5 * r - 0.418688 * g - 0.081312 * b;
                worst = fmax(worst, fmax(fabs(y - ey), fmax(fabs(cb - ecb), fabs(cr - ecr))));
                if (cb < lo) lo = cb;
                if (cr < lo) lo = cr;
                if (cb > hi) hi = cb;
                if (cr > hi) hi = cr;
            }
    CHECK(worst < 1.0, "RGB to YCbCr within 1 level of JFIF (max error %.3f)", worst);
    CHECK(lo >= -128 && hi <= 127,
          "chroma stays in the 8-bit range [-128, 127] (got [%d, %d])", (int)lo, (int)hi);
}

/* Saturated chroma reaches the int16 limit of the RLE payload. */
static void test_saturated_colors_serialize(void)
{
    static const limg_subsampling_t MODES[] = {LIMG_SUBSAMP_444, LIMG_SUBSAMP_422, LIMG_SUBSAMP_420};
    uint8_t pixels[16 * 16 * 3], payload[191 * 12];
    int ok = 1;

    for (int channel = 0; channel < 3; channel += 2)
        for (int s = 0; s < 3; s++) {
            memset(pixels, 0, sizeof(pixels));
            for (int i = channel; i < (int)sizeof(pixels); i += 3) pixels[i] = 255;
            limg_image_t image = {.width = 16, .height = 16, .format = LIMG_FORMAT_RGB888, .data = pixels};
            limg_params_t params = {.quality_factor = 1.0f, .dct_method = LIMG_DCT_SILVEIRA_J7, .subsampling = MODES[s], .flags = LIMG_FLAG_SKIP_QUANTIZATION};
            limg_compressed_t *comp = NULL;
            if (limg_compress(&image, &params, &comp) != LIMG_SUCCESS ||
                limg_frame_payload_encode(comp, 0, payload, sizeof(payload)) < 0) ok = 0;
            limg_free_compressed(comp);
        }
    CHECK(ok, "saturated red and blue serialize with j=7 and no quantization");
}

/* ------------------------------ Block padding --------------------------- */

/* [T81] A.2.4: complete partial blocks by replicating the last column and line. */
static void test_edge_replication(void)
{
    enum { W = 19, H = 13, PW = 32, PH = 16 };
    static uint8_t small[W * H * 3], padded[PW * PH * 3];
    int ok = 1;

    for (int i = 0; i < W * H * 3; i++) small[i] = (uint8_t)random_in(0, 255);

    for (int gray = 0; gray < 2; gray++) {
        int channels = gray ? 1 : 3;
        for (int y = 0; y < PH; y++)
            for (int x = 0; x < PW; x++) {
                int sx = x < W ? x : W - 1, sy = y < H ? y : H - 1;
                for (int c = 0; c < channels; c++)
                    padded[(y * PW + x) * channels + c] = small[(sy * W + sx) * channels + c];
            }
        for (int s = LIMG_SUBSAMP_444; s <= LIMG_SUBSAMP_420; s++) {
            limg_format_t space = gray ? LIMG_FORMAT_GRAY8 : LIMG_FORMAT_RGB888;
            limg_image_t a = {.width = W, .height = H, .format = space, .data = small}, b = {.width = PW, .height = PH, .format = space, .data = padded};
            limg_params_t params = {.quality_factor = 0.5f, .dct_method = LIMG_DCT_MATRIX, .subsampling = (limg_subsampling_t)s};
            limg_compressed_t *ca = NULL, *cb = NULL;
            if (limg_compress(&a, &params, &ca) || limg_compress(&b, &params, &cb)) ok = 0;
            else {
                int bw = (W + 7) / 8, pbw = PW / 8;
                for (int by = 0; by < (H + 7) / 8; by++)
                    for (int bx = 0; bx < bw; bx++)
                        if (memcmp(ca->y_quantized + (by * bw + bx) * 64,
                                   cb->y_quantized + (by * pbw + bx) * 64,
                                   64 * sizeof(int32_t))) ok = 0;
                if (!gray && s != LIMG_SUBSAMP_444 &&
                    (ca->num_blocks_chroma != cb->num_blocks_chroma ||
                     memcmp(ca->cb_quantized, cb->cb_quantized,
                            (size_t)ca->num_blocks_chroma * 64 * sizeof(int32_t)) ||
                     memcmp(ca->cr_quantized, cb->cr_quantized,
                            (size_t)ca->num_blocks_chroma * 64 * sizeof(int32_t)))) ok = 0;
            }
            limg_free_compressed(ca);
            limg_free_compressed(cb);
        }
    }
    CHECK(ok, "partial blocks replicate the last column and line");
}

/* --------------------------------- Decoder ------------------------------ */

/* The largest coefficients a frame can carry must saturate, not overflow. */
static void test_extreme_payload(void)
{
    int ok = 1;
    for (int m = 0; m < NUM_METHODS; m++)
        for (int sign = 0; sign < 2; sign++) {
            limg_compressed_t *comp = limg_frame_alloc_compressed(8, 8, LIMG_SUBSAMP_444,
                                                                  LIMG_COLORSPACE_GRAYSCALE);
            limg_image_t *image = NULL;
            if (!comp) { ok = 0; continue; }
            comp->quality_factor = 32.0f;
            comp->dct_method = METHODS[m].id;
            comp->y_quantized[0] = sign ? INT16_MIN : INT16_MAX;
            if (limg_decompress(comp, &image) != LIMG_SUCCESS) ok = 0;
            else
                for (int i = 0; i < 64; i++)
                    if (image->data[i] != (sign ? 0 : 255)) ok = 0;
            limg_free_image(image);
            image = NULL;
            /* Every coefficient at the limit: meaningful under UBSan. */
            for (int i = 0; i < 64; i++)
                comp->y_quantized[i] = ((i + i / 8 + sign) & 1) ? INT16_MIN : INT16_MAX;
            if (limg_decompress(comp, &image) != LIMG_SUCCESS) ok = 0;
            limg_free_image(image);
            image = NULL;
            /* In-memory coefficients may exceed what a frame can carry. */
            for (int i = 0; i < 64; i++)
                comp->y_quantized[i] = sign ? INT32_MIN : INT32_MAX;
            comp->flags = LIMG_FLAG_SKIP_QUANTIZATION;
            if (limg_decompress(comp, &image) != LIMG_SUCCESS) ok = 0;
            limg_free_image(image);
            limg_free_compressed(comp);
        }
    CHECK(ok, "extreme DC coefficients saturate to black and white");
}

int main(void)
{
    printf("libimage literature conformance %s\n", limg_version());

    for (int m = 0; m < NUM_METHODS; m++) {
        test_forward_matches_matrix(&METHODS[m]);
        test_inverse_is_correctly_rounded(&METHODS[m]);
        test_figures_of_merit(&METHODS[m]);
    }
    test_jpeg_tables();
    test_color_conversion();
    test_saturated_colors_serialize();
    test_edge_replication();
    test_extreme_payload();

    if (g_failures) printf("%d conformance check(s) failed.\n", g_failures);
    else printf("All conformance checks passed.\n");
    return g_failures != 0;
}
