/* COBS takes the zeros out of the data, so that a zero marks the end of each message in a serial port. */

#include "libimage.h"

#include <stdio.h>
#include <string.h>

int main(void)
{
    const uint8_t message[] = {0xA7, 0x00, 0x00, 0x12, 0x34, 0x00, 0xFF};
    uint8_t wire[LIMG_COBS_MAX_ENCODED_LEN(sizeof(message)) + 1], back[sizeof(message)];

    /* Sender */
    int32_t size = limg_cobs_encode(message, sizeof(message), wire, sizeof(wire) - 1);
    if (size < 0) return 1;
    wire[size++] = 0;                           /* the end, which the application adds */
    printf("%zu bytes become %d:", sizeof(message), (int)size);
    for (int i = 0; i < size; i++) printf(" %02X", wire[i]);
    printf("\n");

    /* Receiver: reads up to the zero, and decodes what came before it */
    int32_t length = (int32_t)strlen((const char *)wire);
    int32_t received = limg_cobs_decode(wire, length, back, sizeof(back));
    int equal = received == (int32_t)sizeof(message) && memcmp(message, back, sizeof(message)) == 0;
    printf("%s\n", equal ? "received as sent" : "damaged");
    return !equal;
}
