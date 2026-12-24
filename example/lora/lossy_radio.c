/* The whole path, with a pretended radio that loses one packet in ten: encoder, link, and decoder. */

#include "../common/picture.h"

#include <stdio.h>
#include <stdlib.h>

enum { WIDTH = 128, HEIGHT = 128, FRAMES = 50, INTERVAL = 100 };

/* In place of your radio: it takes the packet to the other side, or loses it. */
static int radio_loses(void) { return rand() % 10 == 0; }

int main(void)
{
    static uint8_t pixels[WIDTH * HEIGHT], data[LORA_FRAME_MAX], frame[LORA_FRAME_MAX];
    lora_codec_t *encoder = lora_open(NULL, WIDTH, HEIGHT), *decoder = lora_open(NULL, WIDTH, HEIGHT);
    lora_sender_t *sender = lora_sender_new();
    lora_receiver_t *receiver = lora_receiver_new();
    if (!encoder || !decoder || !sender || !receiver) return 1;
    lora_rate_t rate;
    lora_rate_start(&rate, 400, 400, 26);

    uint32_t now = 0;                           /* milliseconds */
    int taken = 0, waiting = 0, shown = 0;
    lora_action_t action = LORA_IDLE;
    while (action != LORA_DONE && action != LORA_BROKEN) {
        /* Sending board: a frame every 100 ms */
        if (!waiting && taken < FRAMES && now >= (uint32_t)taken * INTERVAL) {
            make_frame(taken++, pixels, WIDTH, HEIGHT);
            waiting = lora_encode_rate(encoder, &rate, pixels, 0, lora_sender_queued(sender), data, sizeof(data), NULL);
            if (waiting < 0) return 1;
        }
        if (waiting && lora_sender_write(sender, data, waiting) == 1) {     /* 0: no room, try later */
            waiting = 0;
            if (taken == FRAMES) lora_sender_finish(sender);
        }

        uint8_t packet[LORA_PACKET_MAX], reply[LORA_REPLY_SIZE];
        int size, reply_size = 0;
        action = lora_sender_next(sender, now, packet, &size);
        now++;
        if (action != LORA_SEND && action != LORA_ASK) continue;
        now += (uint32_t)size / 7;              /* time on air, close to that of SF5 */

        /* Receiving board */
        if (!radio_loses()) reply_size = lora_receiver_packet(receiver, packet, size, reply);
        int length;
        while ((length = lora_receiver_frame(receiver, frame, sizeof(frame))) > 0) {
            if (lora_decode(decoder, frame, length, NULL) < 0) return 1;
            shown++;                            /* lora_picture(decoder) has the image */
        }

        /* Sending board: after a question it listens to the answer, which may be lost too */
        if (action == LORA_ASK) {
            if (!reply_size || radio_loses() || !lora_sender_heard(sender, reply, reply_size)) lora_sender_silence(sender);
        }
    }

    lora_sender_stats_t stats;
    lora_sender_stats(sender, &stats);
    printf("%d of %d frames in %.1f s; %u packets, %u of them sent again\n", shown, FRAMES, now / 1000.0,
           (unsigned)stats.packets, (unsigned)stats.again);
    make_frame(FRAMES - 1, pixels, WIDTH, HEIGHT);
    printf("last frame with %.1f dB\n", psnr(pixels, lora_picture(decoder), sizeof(pixels)));

    lora_sender_free(sender);
    lora_receiver_free(receiver);
    lora_close(encoder);
    lora_close(decoder);
    return shown != FRAMES;
}
