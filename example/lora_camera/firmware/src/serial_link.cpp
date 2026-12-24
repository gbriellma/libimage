// serial_link.cpp - The computer at the other end of the USB cable
#include "serial_link.h"

namespace serial_link {

void begin()
{
    Serial.setRxBufferSize(20000);
    Serial.begin(921600);
    delay(200);
}

void ok() { Serial.print("{\"ok\":1}\n"); }
void fail(const char *what, int code) { Serial.printf("{\"error\":\"%s\",\"code\":%d}\n", what, code); }

const char *line()
{
    static char text[128];
    static unsigned used;
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            text[used] = 0;
            used = 0;
            if (text[0]) return text;
        } else if (c != '\r' && used < sizeof text - 1) {
            text[used++] = c;
        }
    }
    return nullptr;
}

bool read(uint8_t *to, int size, uint32_t ms)
{
    for (uint32_t start = millis(); size && millis() - start < ms;) {
        int n = Serial.available() ? Serial.read(to, size) : 0;
        if (n > 0) {
            to += n;
            size -= n;
        } else {
            delay(1);
        }
    }
    return !size;
}

void drain()
{
    for (uint32_t last = millis(), start = last; millis() - last < 30 && millis() - start < 300;)
        if (Serial.available()) {
            Serial.read();
            last = millis();
        }
}

uint32_t crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = ~0u;
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

}  // namespace serial_link
