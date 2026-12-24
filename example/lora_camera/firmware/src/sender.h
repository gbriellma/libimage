// sender.h - A task in core 0 that gives the radio what lora_sender_t has to send
#pragma once
#include <stdint.h>

namespace sender {

struct report_t { uint32_t packets, again, asks, failed; int left; };

bool begin();
bool alive();                               // false: the other board stopped answering
int  queued();                              // bytes that wait for the radio
void write(const uint8_t *frame, int size); // waits until there is room
report_t finish();                          // waits until everything has arrived

}  // namespace sender
