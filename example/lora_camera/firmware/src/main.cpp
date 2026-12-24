// Live video over LoRa with two Heltec WiFi LoRa 32 V3 (ESP32-S3, SX1262).
//
// Both boards run this program. A computer sends one command per line, at
// 921600 baud, and the answers are lines of JSON:
//
//   INFO                           board and free memory
//   RADIO <MHz> <kHz> <SF> <CR> <dBm>
//   CAMERA <budget> <target> <floor>       sends frames, see camera.cpp
//   LISTEN                         receives and decodes, until STOP
//   STOP
//   DROP <percent>                 throws packets away, to test losses
#include "camera.h"
#include "radio.h"
#include "receiver.h"
#include "second_core.h"
#include "serial_link.h"

#include <Arduino.h>
#include <libimage.h>

SET_LOOP_TASK_STACK_SIZE(24 * 1024);

static void command(const char *text)
{
    float mhz, khz, budget, target, floor;
    int sf, cr, dbm, percent;
    if (!strcmp(text, "INFO")) {
        Serial.printf("{\"board\":\"%012llx\",\"library\":\"%s\",\"heap\":%u,\"largest\":%u}\n", (unsigned long long)ESP.getEfuseMac(),
                      limg_version(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
        return;
    }
    if (sscanf(text, "DROP %d", &percent) == 1) {
        lora_radio::dropPercent = percent;
        serial_link::ok();
        return;
    }
    receiver::end();                        // the others need the radio
    if (sscanf(text, "RADIO %f %f %d %d %d", &mhz, &khz, &sf, &cr, &dbm) == 5) {
        int code = lora_radio::configure(mhz, khz, sf, cr, dbm);
        if (code) serial_link::fail("radio", code);
        else serial_link::ok();
    } else if (sscanf(text, "CAMERA %f %f %f", &budget, &target, &floor) == 3) {
        camera::run(budget, target, floor);
    } else if (!strcmp(text, "LISTEN")) {
        if (receiver::begin()) serial_link::ok();
        else serial_link::fail("memory", ESP.getMaxAllocHeap());
    } else if (!strcmp(text, "STOP")) {
        serial_link::ok();
    } else {
        serial_link::fail("command", 0);
    }
}

void setup()
{
    serial_link::begin();
    while (!lora_radio::begin()) delay(1000);
    if (!second_core::begin()) serial_link::fail("task", 0);
    Serial.print("{\"ready\":1}\n");
}

void loop()
{
    if (receiver::running()) receiver::poll();
    if (const char *text = serial_link::line()) command(text);
}
