// second_core.cpp - A task in core 0 that runs half of the work of the encoder
#include "second_core.h"

#include <Arduino.h>
#include <libimage/lora.h>

namespace second_core {

static void (*volatile job)(void *);
static void *volatile data;
static TaskHandle_t task;

static void loop(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!job) continue;
        job(data);
        __sync_synchronize();
        job = nullptr;
    }
}

static void start(void (*what)(void *), void *with)
{
    data = with;
    __sync_synchronize();
    job = what;
    xTaskNotifyGive(task);
}

static void wait()
{
    while (job) {}
    __sync_synchronize();
}

bool begin()
{
    // Below the task of the radio, which must answer in time.
    if (xTaskCreatePinnedToCore(loop, "encoder", 12 * 1024, nullptr, 2, &task, 0) != pdPASS) return false;
    lora_set_helper(start, wait);
    return true;
}

}  // namespace second_core
