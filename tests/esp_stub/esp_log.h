/* Checks the arguments like the real macros, but prints nothing. */
#ifndef ESP_LOG_STUB_H
#define ESP_LOG_STUB_H

#include <stdio.h>

#define ESP_LOG_STUB(tag, ...) do { if (0) { puts(tag); printf(__VA_ARGS__); } } while (0)
#define ESP_LOGI(tag, ...) ESP_LOG_STUB(tag, __VA_ARGS__)
#define ESP_LOGE(tag, ...) ESP_LOG_STUB(tag, __VA_ARGS__)

#endif
