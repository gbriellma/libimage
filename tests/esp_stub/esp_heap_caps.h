/* Host stand-in for the ESP-IDF heap API: a board whose PSRAM may be missing. */
#ifndef ESP_HEAP_CAPS_STUB_H
#define ESP_HEAP_CAPS_STUB_H

#include <stddef.h>
#include <stdint.h>

#define MALLOC_CAP_8BIT   (1u << 2)
#define MALLOC_CAP_SPIRAM (1u << 10)

void *heap_caps_malloc(size_t size, uint32_t caps);
void *heap_caps_calloc(size_t n, size_t size, uint32_t caps);
void *heap_caps_malloc_prefer(size_t size, size_t num, ...);
void *heap_caps_calloc_prefer(size_t n, size_t size, size_t num, ...);
void heap_caps_free(void *ptr);
size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_largest_free_block(uint32_t caps);

#endif
