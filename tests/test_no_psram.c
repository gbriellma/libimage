/**
 * @file test_no_psram.c
 * @brief Builds the ESP code path on the host and runs it without PSRAM.
 */

#include "esp_heap_caps.h"
#include "libimage.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_has_psram, g_psram_allocs, g_internal_allocs;

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        if (!g_has_psram) return NULL;
        g_psram_allocs++;
    } else {
        g_internal_allocs++;
    }
    return malloc(size);
}

void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
{
    void *p = heap_caps_malloc(n * size, caps);
    return p ? memset(p, 0, n * size) : NULL;
}

void *heap_caps_malloc_prefer(size_t size, size_t num, ...)
{
    void *p = NULL;
    va_list caps;
    va_start(caps, num);
    while (num-- && !p) p = heap_caps_malloc(size, va_arg(caps, unsigned int));
    va_end(caps);
    return p;
}

void *heap_caps_calloc_prefer(size_t n, size_t size, size_t num, ...)
{
    void *p = NULL;
    va_list caps;
    va_start(caps, num);
    while (num-- && !p) p = heap_caps_calloc(n, size, va_arg(caps, unsigned int));
    va_end(caps);
    return p;
}

void heap_caps_free(void *ptr) { free(ptr); }
size_t heap_caps_get_free_size(uint32_t caps) { (void)caps; return 0; }
size_t heap_caps_get_largest_free_block(uint32_t caps) { (void)caps; return 0; }

static int round_trip(void)
{
    static uint8_t pixels[40 * 24 * 3];
    limg_image_t image = {.width = 40, .height = 24, .format = LIMG_FORMAT_RGB888, .data = pixels};
    limg_params_t params = {.quality_factor = 0.5f, .dct_method = LIMG_DCT_SILVEIRA_J7, .subsampling = LIMG_SUBSAMP_420};
    limg_compressed_t *comp = NULL;
    limg_image_t *out = NULL;
    int ok;

    for (size_t i = 0; i < sizeof(pixels); i++) pixels[i] = (uint8_t)(i / 12);
    g_psram_allocs = g_internal_allocs = 0;
    ok = limg_compress(&image, &params, &comp) == LIMG_SUCCESS &&
         limg_decompress(comp, &out) == LIMG_SUCCESS;
    limg_free_image(out);
    limg_free_compressed(comp);
    return ok;
}

static int check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "[ok]" : "[FAIL]", what);
    return !ok;
}

int main(void)
{
    int failures = 0;

    g_has_psram = 1;
    failures += check(round_trip() && g_psram_allocs >= 4, "large buffers go to PSRAM when it exists");
    g_has_psram = 0;
    failures += check(round_trip() && g_psram_allocs == 0, "codec works in internal RAM without PSRAM");
    return failures != 0;
}
