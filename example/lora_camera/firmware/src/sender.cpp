// sender.cpp - A task in core 0 that gives the radio what lora_sender_t has to send
#include "sender.h"

#include "radio.h"

#include <Arduino.h>
#include <libimage/lora.h>

namespace sender {

static lora_sender_t *link;
static TaskHandle_t task;
static volatile bool busy;
static uint32_t failed;

static void hear()
{
    lora_radio::listen();
    uint32_t limit = 30 + lora_radio::airTime(LORA_REPLY_SIZE);
    for (uint32_t start = millis(); millis() - start < limit;) {
        uint8_t packet[LORA_PACKET_MAX];
        if (!lora_radio::wait(5)) continue;
        int size = lora_radio::read(packet, sizeof packet);
        if (size > 0 && lora_sender_heard(link, packet, size)) return;
    }
    lora_sender_silence(link);
}

static void loop(void *)
{
    static uint8_t packet[LORA_PACKET_MAX];
    lora_radio::attach();
    for (int size;;) {
        lora_action_t action = lora_sender_next(link, millis(), packet, &size);
        if (action == LORA_DONE || action == LORA_BROKEN) break;
        if (action == LORA_IDLE) {
            vTaskDelay(1);
            continue;
        }
        if (!lora_radio::send(packet, size)) failed++;
        if (action == LORA_ASK) hear();
    }
    busy = false;
    vTaskSuspend(nullptr);
}

bool begin()
{
    link = lora_sender_new();
    if (!link) return false;
    failed = 0;
    busy = true;
    if (xTaskCreatePinnedToCore(loop, "radio", 6 * 1024, nullptr, 5, &task, 0) != pdPASS) {
        busy = false;
        lora_sender_free(link);
        link = nullptr;
        return false;
    }
    return true;
}

bool alive() { return busy; }
int queued() { return lora_sender_queued(link); }

void write(const uint8_t *frame, int size)
{
    while (busy && !lora_sender_write(link, frame, size)) delay(1);
}

report_t finish()
{
    lora_sender_stats_t stats;
    lora_sender_finish(link);
    while (busy) delay(1);
    lora_radio::detach();
    vTaskDelete(task);
    lora_sender_stats(link, &stats);
    report_t report = {stats.packets, stats.again, stats.asks, failed, queued()};
    lora_sender_free(link);
    link = nullptr;
    return report;
}

}  // namespace sender
