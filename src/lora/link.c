/* link.c - Delivers frames in order over packets that may be lost
 *
 * Selective repeat with a window of 16 packets. Neither side knows about radios
 * or clocks: they say what to send and take what was heard. */

#include "core/internal.h"
#include "libimage/lora.h"

#include <stdatomic.h>

enum {
    HEAD = 2, BODY = LORA_PACKET_MAX - HEAD,
    WINDOW = 16, ASK_EVERY = 16,        /* the map of a reply has 24 bits */
    SLOTS = 2 * WINDOW, RING = 16384, JOINED = 8192,
    PATIENCE = 60, PARTIAL_MS = 40, QUIET_MS = 250,
    DATA = 0x50, ASKS = 1, NEWS = 0x60
};

/* A frame goes after its length: one byte below 128, else two. */
static int put_length(uint8_t head[2], int size)
{
    if (size < 128) { head[0] = (uint8_t)size; return 1; }
    head[0] = (uint8_t)(128 | size >> 8);
    head[1] = (uint8_t)size;
    return 2;
}

/* ========== Sender ========== */

typedef struct {
    uint8_t data[LORA_PACKET_MAX];
    int16_t size;
} sent_t;

struct lora_sender {
    /* written by one thread and read by the other; both only grow */
    _Atomic uint32_t in, out;
    _Atomic int ended;
    uint8_t ring[RING];
    /* only of the thread of the radio */
    sent_t window[WINDOW];
    uint8_t base, next;                 /* oldest packet not confirmed, and the number of the next one */
    int since;                          /* packets since the last question */
    int waiting; uint32_t waiting_from; /* a packet that is not full */
    int quiet; uint32_t quiet_from;     /* nothing to send, but not everything is confirmed */
    int listening, question, broken;    /* question: ask again, without data */
    uint32_t missing; int cursor;       /* packets to send again, from the oldest */
    int silent, fewest;                 /* questions without progress */
    lora_sender_stats_t stats;
};

lora_sender_t *lora_sender_new(void)
{
    lora_sender_t *s = CODEC_CALLOC_SMALL(1, sizeof(*s));
    if (s) s->fewest = WINDOW + 1;
    return s;
}

void lora_sender_free(lora_sender_t *s) { CODEC_FREE(s); }

int lora_sender_queued(const lora_sender_t *s)
{
    return (int)(atomic_load_explicit(&s->in, memory_order_acquire) - atomic_load_explicit(&s->out, memory_order_acquire));
}

int lora_sender_write(lora_sender_t *s, const uint8_t *frame, int size)
{
    uint8_t head[2];
    uint32_t in = atomic_load_explicit(&s->in, memory_order_relaxed);
    if (size < 1 || size > LORA_FRAME_MAX) return -1;
    int extra = put_length(head, size);
    if (RING - lora_sender_queued(s) < extra + size) return 0;
    for (int i = 0; i < extra; i++) s->ring[(in + (uint32_t)i) % RING] = head[i];
    in += (uint32_t)extra;
    uint32_t at = in % RING, first = RING - at < (uint32_t)size ? RING - at : (uint32_t)size;
    memcpy(s->ring + at, frame, first);
    memcpy(s->ring, frame + first, (size_t)size - first);
    atomic_store_explicit(&s->in, in + (uint32_t)size, memory_order_release);
    return 1;
}

void lora_sender_finish(lora_sender_t *s) { atomic_store_explicit(&s->ended, 1, memory_order_release); }

void lora_sender_stats(const lora_sender_t *s, lora_sender_stats_t *stats) { *stats = s->stats; }

static lora_action_t ask(lora_sender_t *s)
{
    s->listening = 1; s->question = 0; s->since = 0; s->quiet = 0;
    s->stats.packets++; s->stats.asks++;
    return LORA_ASK;
}

/* Sends again what the last reply said was missing. The last one asks. */
static lora_action_t repeat(lora_sender_t *s, uint8_t *packet, int *size)
{
    while (!(s->missing >> s->cursor & 1)) s->cursor++;
    sent_t *p = &s->window[(uint8_t)(s->base + s->cursor) % WINDOW];
    s->missing &= ~(1u << s->cursor);
    memcpy(packet, p->data, (size_t)p->size);
    *size = p->size;
    packet[0] = (uint8_t)(s->missing ? DATA : DATA | ASKS);
    s->stats.again++;
    if (!s->missing) return ask(s);
    s->stats.packets++;
    return LORA_SEND;
}

lora_action_t lora_sender_next(lora_sender_t *s, uint32_t now, uint8_t packet[LORA_PACKET_MAX], int *size)
{
    *size = 0;
    if (s->broken) return LORA_BROKEN;
    if (s->listening) return LORA_IDLE;
    if (s->missing) return repeat(s, packet, size);

    /* the end is read first: nothing is written after it */
    int ended = atomic_load_explicit(&s->ended, memory_order_acquire);
    int ready = lora_sender_queued(s), unsure = (uint8_t)(s->next - s->base);
    if (!s->question && unsure < WINDOW && ready > 0) {
        if (ready < BODY && !ended && !s->waiting) { s->waiting = 1; s->waiting_from = now; }
        if (ready >= BODY || ended || now - s->waiting_from > PARTIAL_MS) {
            sent_t *p = &s->window[s->next % WINDOW];
            uint32_t out = atomic_load_explicit(&s->out, memory_order_relaxed);
            int n = ready < BODY ? ready : BODY;
            for (int i = 0; i < n; i++) p->data[HEAD + i] = s->ring[(out + (uint32_t)i) % RING];
            atomic_store_explicit(&s->out, out + (uint32_t)n, memory_order_release);
            s->waiting = 0; s->quiet = 0; s->since++; unsure++;
            int asks = s->since >= ASK_EVERY || unsure == WINDOW || (ended && ready == n);
            p->data[0] = (uint8_t)(DATA | (asks ? ASKS : 0));
            p->data[1] = s->next++;
            p->size = (int16_t)(HEAD + n);
            memcpy(packet, p->data, (size_t)p->size);
            *size = p->size;
            if (asks) return ask(s);
            s->stats.packets++;
            return LORA_SEND;
        }
    }
    if (unsure && !ready && !s->quiet) { s->quiet = 1; s->quiet_from = now; }
    int paused = unsure && !ready && now - s->quiet_from > QUIET_MS;
    if (s->question || paused || (unsure && ((ended && !ready) || unsure == WINDOW))) {
        packet[0] = DATA | ASKS;
        packet[1] = s->next;
        *size = HEAD;
        return ask(s);
    }
    return ended && !ready ? LORA_DONE : LORA_IDLE;
}

static void no_progress(lora_sender_t *s) { if (++s->silent >= PATIENCE) s->broken = 1; }

int lora_sender_heard(lora_sender_t *s, const uint8_t *packet, int size)
{
    if (!s->listening || size != LORA_REPLY_SIZE || packet[0] != NEWS) return 0;
    if ((uint8_t)(packet[1] - s->base) > (uint8_t)(s->next - s->base)) return 0;    /* of an old question */
    uint32_t map = packet[2] | (uint32_t)packet[3] << 8 | (uint32_t)packet[4] << 16;
    int left = 0;
    s->listening = 0; s->cursor = 0; s->missing = 0;
    s->base = packet[1];
    for (int i = 0; i < (uint8_t)(s->next - s->base); i++)
        if (!(map >> i & 1)) { s->missing |= 1u << i; left++; }
    if (!left) { s->silent = 0; s->fewest = WINDOW + 1; }
    else if (left < s->fewest) { s->fewest = left; s->silent = 0; }
    else no_progress(s);
    return 1;
}

void lora_sender_silence(lora_sender_t *s)
{
    if (!s->listening) return;
    s->listening = 0; s->question = 1;
    no_progress(s);
}

/* ========== Receiver ========== */

typedef struct {
    uint8_t data[BODY];
    int16_t size;                       /* 0: empty */
} slot_t;

struct lora_receiver {
    slot_t slots[SLOTS];
    uint8_t expected;                   /* next packet to join */
    int used;
    uint8_t joined[JOINED];
};

lora_receiver_t *lora_receiver_new(void) { return CODEC_CALLOC_SMALL(1, sizeof(lora_receiver_t)); }
void lora_receiver_free(lora_receiver_t *r) { CODEC_FREE(r); }

static void join(lora_receiver_t *r)
{
    for (slot_t *p; (p = &r->slots[r->expected % SLOTS])->size && r->used + p->size <= JOINED; r->expected++) {
        memcpy(r->joined + r->used, p->data, (size_t)p->size);
        r->used += p->size;
        p->size = 0;
    }
}

int lora_receiver_packet(lora_receiver_t *r, const uint8_t *packet, int size, uint8_t reply[LORA_REPLY_SIZE])
{
    if (size < HEAD || size > LORA_PACKET_MAX || (packet[0] & 0xF0) != DATA) return 0;
    int ahead = (int8_t)(packet[1] - r->expected);
    if (size > HEAD && ahead >= 0 && ahead < SLOTS) {
        slot_t *p = &r->slots[packet[1] % SLOTS];
        if (!p->size) { memcpy(p->data, packet + HEAD, (size_t)size - HEAD); p->size = (int16_t)(size - HEAD); }
        join(r);
    }
    if (!(packet[0] & ASKS)) return 0;
    /* packets that wait for room in "joined" are safe too */
    int safe = 0;
    uint32_t map = 0;
    while (safe < SLOTS && r->slots[(uint8_t)(r->expected + safe) % SLOTS].size) safe++;
    for (int i = 0; i < 24 && safe + i < SLOTS; i++)
        if (r->slots[(uint8_t)(r->expected + safe + i) % SLOTS].size) map |= 1u << i;
    reply[0] = NEWS;
    reply[1] = (uint8_t)(r->expected + safe);
    for (int i = 0; i < 3; i++) reply[2 + i] = (uint8_t)(map >> (8 * i));
    return LORA_REPLY_SIZE;
}

int lora_receiver_frame(lora_receiver_t *r, uint8_t *frame, int capacity)
{
    join(r);
    if (!r->used) return 0;
    int head = r->joined[0] & 128 ? 2 : 1;
    if (r->used < head) return 0;
    int size = head == 2 ? (r->joined[0] & 127) << 8 | r->joined[1] : r->joined[0];
    if (size < 1 || size > LORA_FRAME_MAX || size > capacity) return -1;
    if (r->used < head + size) return 0;
    memcpy(frame, r->joined + head, (size_t)size);
    r->used -= head + size;
    memmove(r->joined, r->joined + head + size, (size_t)r->used);
    return size;
}
