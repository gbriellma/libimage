// camera.cpp - The board that sends
//
// The board asks for each frame while it encodes the one before, so that the
// serial port takes no time from the encoder. A frame: "FR", size (2 bytes),
// CRC-32, both little-endian, and the data of lora_feed_decode().
#include "camera.h"

#include "sender.h"
#include "serial_link.h"

#include <Arduino.h>
#include <libimage/lora.h>

namespace camera {

constexpr int INTERVAL = 100;               // ms between frames
constexpr int PACKED_MAX = 24480;

enum class got { FRAME, DAMAGED, END, NOTHING };

static uint8_t packed[PACKED_MAX], pixels[WIDTH * HEIGHT] __attribute__((aligned(16)));

static got receive()
{
    uint8_t head[8];
    if (!serial_link::read(head, sizeof head, 5000)) return got::NOTHING;
    int size = head[2] | head[3] << 8;
    uint32_t crc = head[4] | head[5] << 8 | head[6] << 16 | (uint32_t)head[7] << 24;
    if (head[0] != 'F' || head[1] != 'R' || size > PACKED_MAX) return got::DAMAGED;
    if (!size) return got::END;
    if (!serial_link::read(packed, size, 1000) || serial_link::crc32(packed, size) != crc) return got::DAMAGED;
    return lora_feed_decode(packed, size, pixels, WIDTH, HEIGHT) ? got::DAMAGED : got::FRAME;
}

// Tries less when it is late for the camera.
static int saving(int late) { return late < 25 ? 0 : late < 50 ? 1 : late < 90 ? 2 : 3; }

static const char *stream(lora_codec_t *codec, lora_rate_t *rate, int &n)
{
    static uint8_t out[LORA_FRAME_MAX];
    int late = 0, bad = 0;
    Serial.print("{\"want\":0}\n");
    while (sender::alive()) {
        got what = receive();
        if (what == got::NOTHING) return "silence";
        if (what == got::END) return "asked";
        if (what == got::DAMAGED) {         // asks for the same frame again
            if (++bad > 10) return "serial";
            serial_link::drain();
            Serial.printf("{\"want\":%d,\"bad\":%d}\n", n, bad);
            continue;
        }
        bad = 0;
        Serial.printf("{\"want\":%d}\n", n + 1);

        lora_info_t info;
        uint32_t start = millis(), us = micros();
        int queued = sender::queued(), level = saving(late);
        lora_set_saving(codec, level);
        int size = lora_encode_rate(codec, rate, pixels, n == 0, queued, out, sizeof out, &info);
        us = micros() - us;
        if (size < 0) return "encoder";
        sender::write(out, size);
        Serial.printf("{\"n\":%d,\"bytes\":%d,\"us\":%lu,\"psnr\":%.3f,\"step\":%.2f,\"queued\":%d,\"saving\":%d,\"crc\":%lu}\n",
                      n, size, (unsigned long)us, info.psnr, info.step, queued, level,
                      (unsigned long)serial_link::crc32(lora_picture(codec), WIDTH * HEIGHT));
        late = constrain(late + (int)(millis() - start) - INTERVAL, 0, 200);
        n++;
    }
    return "radio";
}

void run(float budget, float target, float floor)
{
    lora_rate_t rate;
    lora_codec_t *codec = lora_open(nullptr, WIDTH, HEIGHT);
    int n = 0;
    if (!codec || !sender::begin()) {
        lora_close(codec);
        serial_link::fail("memory", ESP.getMaxAllocHeap());
        return;
    }
    lora_rate_start(&rate, budget, target, floor);
    const char *end = stream(codec, &rate, n);
    sender::report_t r = sender::finish();
    lora_close(codec);
    Serial.printf("{\"end\":\"%s\"}\n", end);
    Serial.printf("{\"sent\":%d,\"packets\":%lu,\"again\":%lu,\"asks\":%lu,\"failed\":%lu,\"left\":%d,\"heap\":%u}\n", n,
                  (unsigned long)r.packets, (unsigned long)r.again, (unsigned long)r.asks, (unsigned long)r.failed, r.left,
                  ESP.getFreeHeap());
}

}  // namespace camera
