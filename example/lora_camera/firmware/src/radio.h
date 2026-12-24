// radio.h - The SX1262 of the Heltec WiFi LoRa 32 V3. Only one task may use it at a time.
#pragma once
#include <Arduino.h>

namespace lora_radio {

bool begin();                               // false: the error was printed
int  configure(float mhz, float khz, int sf, int cr, int dbm);      // 0, or the code of RadioLib

// The task that calls attach() is the one that uses the radio from then on: packets wake it up.
void attach();
void detach();
bool wait(uint32_t ms);                     // until a packet has come or gone

void listen();
bool send(const uint8_t *packet, int size);
int  read(uint8_t *packet, int capacity);   // size of the packet that came, or -1 if it is damaged
uint32_t airTime(int size);                 // in ms

extern volatile float rssi, snr;            // of the last packet
extern int dropPercent, dropped;            // packets thrown away on purpose, to test losses

}  // namespace lora_radio
