// receiver.cpp - The board that receives
//
// A task in core 0 answers the radio and puts the packets in order, so that none
// is lost while core 1 decodes. Each frame is decoded as soon as it is complete.
#include "receiver.h"

#include "camera.h"
#include "radio.h"
#include "serial_link.h"

#include <Arduino.h>
#include <libimage/lora.h>
#include <mbedtls/base64.h>

namespace receiver {

static lora_receiver_t *link;
static lora_codec_t *codec;
static SemaphoreHandle_t mutex;             // of the link, which both cores use
static TaskHandle_t task;
static volatile bool on, busy;
static volatile uint32_t damaged;
static int frames;

static void loop(void *)
{
    static uint8_t packet[LORA_PACKET_MAX];
    uint8_t reply[LORA_REPLY_SIZE];
    lora_radio::attach();
    lora_radio::listen();
    while (on) {
        if (!lora_radio::wait(5)) continue;
        int size = lora_radio::read(packet, sizeof packet);
        if (size < 0) {
            damaged++;
            lora_radio::listen();
            continue;
        }
        xSemaphoreTake(mutex, portMAX_DELAY);
        int answer = lora_receiver_packet(link, packet, size, reply);
        xSemaphoreGive(mutex);
        if (!answer) continue;              // the radio goes on listening
        delay(2);                           // the other one needs time to start to listen
        lora_radio::send(reply, answer);
        lora_radio::listen();
    }
    busy = false;
    vTaskSuspend(nullptr);
}

bool running() { return on; }

bool begin()
{
    end();
    if (!mutex) mutex = xSemaphoreCreateMutex();
    link = lora_receiver_new();
    codec = lora_open(nullptr, camera::WIDTH, camera::HEIGHT);
    damaged = frames = lora_radio::dropped = 0;
    if (mutex && link && codec) {
        on = busy = true;
        if (xTaskCreatePinnedToCore(loop, "radio", 5 * 1024, nullptr, 5, &task, 0) == pdPASS) return true;
        task = nullptr;
        on = busy = false;
    }
    end();
    return false;
}

void end()
{
    on = false;
    while (busy) delay(1);
    if (task) {
        lora_radio::detach();
        vTaskDelete(task);
        task = nullptr;
    }
    lora_receiver_free(link);
    lora_close(codec);
    link = nullptr;
    codec = nullptr;
}

void poll()
{
    static uint8_t frame[LORA_FRAME_MAX];
    static unsigned char text[LORA_FRAME_MAX * 4 / 3 + 8];
    xSemaphoreTake(mutex, portMAX_DELAY);
    int size = lora_receiver_frame(link, frame, sizeof frame);
    xSemaphoreGive(mutex);
    if (!size) {
        delay(1);
        return;
    }
    if (size < 0) {
        serial_link::fail("frame", size);
        end();
        return;
    }
    uint32_t us = micros();
    bool right = lora_decode(codec, frame, size, nullptr) >= 0;
    us = micros() - us;
    size_t length = 0;
    mbedtls_base64_encode(text, sizeof text, &length, frame, size);
    Serial.printf("{\"f\":%d,\"ok\":%d,\"us\":%lu,\"crc\":%lu,\"rssi\":%.1f,\"snr\":%.1f,\"damaged\":%lu,\"dropped\":%d,\"data\":\"",
                  frames++, right, (unsigned long)us,
                  (unsigned long)serial_link::crc32(lora_picture(codec), camera::WIDTH * camera::HEIGHT), lora_radio::rssi,
                  lora_radio::snr, (unsigned long)damaged, lora_radio::dropped);
    Serial.write(text, length);
    Serial.print("\"}\n");
}

}  // namespace receiver
