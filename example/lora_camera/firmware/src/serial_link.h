// serial_link.h - The computer at the other end of the USB cable: commands in, lines of JSON out
#pragma once
#include <Arduino.h>

namespace serial_link {

void begin();
void ok();
void fail(const char *what, int code);

// The next line, or nullptr if it is not complete yet.
const char *line();

// Exactly "size" bytes, or false after "ms".
bool read(uint8_t *to, int size, uint32_t ms);
// Until nothing comes for 30 ms.
void drain();

uint32_t crc32(const uint8_t *data, size_t size);

}  // namespace serial_link
