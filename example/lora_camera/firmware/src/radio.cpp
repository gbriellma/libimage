// radio.cpp - The SX1262 of the Heltec WiFi LoRa 32 V3
#include "radio.h"

#include "serial_link.h"

#include <RadioLib.h>
#include <SPI.h>

namespace lora_radio {

constexpr int SCK_PIN = 9, MISO_PIN = 11, MOSI_PIN = 10, NSS = 8, DIO1 = 14, RESET = 12, BUSY = 13;

static Module *chip = new Module(NSS, DIO1, RESET, BUSY, SPI, SPISettings(10000000, MSBFIRST, SPI_MODE0));
static SX1262 radio = chip;
static TaskHandle_t waiting;

volatile float rssi, snr;
int dropPercent, dropped;

static bool dropIt()
{
    if (!dropPercent || (int)(esp_random() % 100) >= dropPercent) return false;
    dropped++;
    return true;
}

bool begin()
{
    SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, NSS);
    pinMode(DIO1, INPUT);
    int code = radio.begin(920.0, 500.0, 7, 5, 0x6E, -9, 8, 1.8);
    if (!code) code = radio.setDio2AsRfSwitch(true);
    if (!code) code = radio.setCRC(2);
    if (!code) {
        // The oscillator stays on, also after a packet: it takes 5 ms to start, and an answer would come
        // before that. This goes after begin(), which sets the supply of the oscillator.
        radio.standbyXOSC = true;
        uint8_t after = RADIOLIB_SX126X_RX_TX_FALLBACK_MODE_STDBY_XOSC;
        code = chip->SPIwriteStream(RADIOLIB_SX126X_CMD_SET_RX_TX_FALLBACK_MODE, &after, 1);
    }
    if (code) serial_link::fail("radio_begin", code);
    return !code;
}

int configure(float mhz, float khz, int sf, int cr, int dbm)
{
    radio.standby();
    int code = radio.setFrequency(mhz);
    if (!code) code = radio.setBandwidth(khz);
    if (!code) code = radio.setSpreadingFactor(sf);
    if (!code) code = radio.setCodingRate(cr);
    if (!code) code = radio.setOutputPower(dbm);
    return code;
}

static void IRAM_ATTR onEvent()
{
    BaseType_t switchNow = pdFALSE;
    if (waiting) vTaskNotifyGiveFromISR(waiting, &switchNow);
    if (switchNow) portYIELD_FROM_ISR();
}

void attach()
{
    radio.standby();
    waiting = xTaskGetCurrentTaskHandle();
    attachInterrupt(digitalPinToInterrupt(DIO1), onEvent, RISING);
}

void detach()
{
    detachInterrupt(digitalPinToInterrupt(DIO1));
    waiting = nullptr;
    radio.standby();
}

bool wait(uint32_t ms)
{
    for (uint32_t start = millis(); !digitalRead(DIO1);) {
        if (millis() - start >= ms) return false;
        ulTaskNotifyTake(pdTRUE, 1);
    }
    return true;
}

void listen()
{
    ulTaskNotifyTake(pdTRUE, 0);
    radio.startReceive();
}

bool send(const uint8_t *packet, int size)
{
    ulTaskNotifyTake(pdTRUE, 0);
    if (radio.startTransmit(packet, size)) return false;
    wait(400);
    radio.finishTransmit();
    return true;
}

int read(uint8_t *packet, int capacity)
{
    int size = radio.getPacketLength(), code = radio.readData(packet, min(size, capacity));
    if (code || size > capacity || dropIt()) return -1;
    rssi = radio.getRSSI();
    snr = radio.getSNR();
    return size;
}

uint32_t airTime(int size) { return radio.getTimeOnAir(size) / 1000; }

}  // namespace lora_radio
