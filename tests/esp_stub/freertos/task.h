#ifndef FREERTOS_TASK_STUB_H
#define FREERTOS_TASK_STUB_H

#include "freertos/FreeRTOS.h"

#define taskYIELD() ((void)0)
static inline TickType_t xTaskGetTickCount(void) { return 0; }

#endif
