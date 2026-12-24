/**
 * @file lora.h
 * @brief Live gray video over LoRa: a video codec for a few hundred bytes per
 *        frame, and a link that delivers them in order over packets that get lost
 *
 *   sender:   pixels -> lora_encode_rate() -> lora_sender_t -> your radio
 *   receiver: your radio -> lora_receiver_t -> lora_decode() -> pixels
 *
 * Nothing here touches a radio, a clock or a thread: the application does.
 * example/lora_camera is a complete system with two ESP32-S3 boards.
 *
 * Encoder and decoder follow each other in single precision. Both must come
 * from the same version of the library, with the same options, built with
 * -ffp-contract=off as the build files here do.
 */

#ifndef LIMG_LORA_H
#define LIMG_LORA_H

#include "libimage/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ======================== Options of the codec ========================
 *
 * The bitstream does not carry them. Start from lora_default_config(), which
 * has the best result of the experiments, and give both sides the same. */
enum {
    LORA_SIZES,     /* transforms allowed, bits: 1 = 4x4, 2 = 8x8, 4 = 16x16 */
    LORA_FULL,      /* 1: intra modes tried in full; 0: only the closest one */
    LORA_RATES,     /* 1: probabilities are the mean of a fast and a slow estimate; 2: slower fast one; 3: faster slow one */
    LORA_CONTEXT,   /* 1: significance also looks at the two coefficients before */
    LORA_QUARTER,   /* 1: motion in quarters of a pixel */
    LORA_TAPS,      /* 2, 4 or 6: length of the interpolation filter; 5: a softer one of 4 */
    LORA_SPLIT,     /* 1: a macroblock may have four motion vectors */
    LORA_MERGE,     /* candidates of motion for copied macroblocks, 1 to 4 */
    LORA_KEY,       /* every so many frames, one is better and becomes the second reference; 0: never */
    LORA_GOLD,      /* 1: the second reference is used */
    LORA_DEBLOCK,   /* strength in eighths; 0: none */
    LORA_SPIN,      /* shifted grids of the denoising filter in the loop; 0: none */
    LORA_WIENER,    /* 1: linear filter with coefficients sent in each frame */
    LORA_SQUARE,    /* 1: motion search with squared differences, which the ESP32-S3 computes 16 at a time; 0: absolute */
    LORA_RANGE,     /* first distance of the motion search, in pixels */
    LORA_PLANE,     /* 1: smooth intra mode in place of the gradient one */
    LORA_FINE,      /* neighbours tried around each position between pixels: 4 or 8 */
    LORA_PRUNE,     /* 1: 4x4 and 16x16 are not tried if 8x8 leaves nothing; 2 or more: nor if it leaves too much or too little */
    LORA_BOTH,      /* 1: a macroblock may use the mean of the two references; 2 or 3: only if its error is 10% or 25% less */
    LORA_BANKS,     /* 1: key and halfway frames have their own probabilities */
    LORA_AREA,      /* 1: significance looks at the levels above and at the left; 2: so do the levels beyond 1 */
    LORA_MORE,      /* 1: levels from 3 to 8 have probabilities of their own */
    LORA_ADAPT,     /* a macroblock may have a step this many eighths of an octave finer or coarser; 0: no */
    LORA_OFTEN,     /* 1: the halfway frame also becomes the second reference */
    LORA_MIX,       /* 1 to 6: estimates are joined with weights learned on the way, faster if larger; 0: mean of two */
    LORA_COUNT
};
enum {
    LORA_NUM_LAMBDA,    /* cost of a bit, in step^2 */
    LORA_NUM_INTRA,     /* factor of the step in intra frames */
    LORA_NUM_KEY,       /* the same in key frames */
    LORA_NUM_REST,      /* the same in the other frames */
    LORA_NUM_SPIN,      /* threshold of LORA_SPIN, in steps */
    LORA_NUM_EXIT,      /* error per pixel, in step^2, below which the search ends */
    LORA_NUM_MOTION,    /* cost of a bit in the motion search */
    LORA_NUM_GATE,      /* intra is not tried if the error is below this part of the contrast of the block */
    LORA_NUM_HALF,      /* factor of the step halfway between two key frames */
    LORA_NUM_BIAS,      /* a level of 1 is rebuilt this part of a step closer to zero, the others half of it */
    LORA_NUM_PICK,      /* one vector is not transformed if four have less than this part of its error; 0: always */
    LORA_NUM_QUARTER,   /* factor of the step at one and three quarters of the way between two key frames */
    LORA_NUM_COUNT
};
typedef struct {
    int32_t tool[LORA_COUNT];
    float num[LORA_NUM_COUNT];
} lora_config_t;

LIMG_API void lora_default_config(lora_config_t *config);

/* ======================== Codec ========================
 *
 * One codec either encodes or decodes. Only one thread may use it at a time.
 * Width and height are multiples of 16, from 16 to 352. */
typedef struct lora_codec lora_codec_t;

typedef struct {
    float psnr;                     /* dB, only from the encoder */
    float step;
    int32_t intra, skipped, intra_blocks, split_blocks, gold_blocks, size16, size4;
} lora_info_t;

/* config: NULL for the default. Returns NULL if an option is not valid or if
 * memory is short: about 95 KB for 128x128, which should be internal RAM. The
 * first call prepares tables shared by all codecs, so it must not run at the
 * same time as another one. */
LIMG_API lora_codec_t *lora_open(const lora_config_t *config, int width, int height);
LIMG_API void lora_close(lora_codec_t *codec);

/* Encodes width * height gray pixels with a step from 4 to 300: larger means
 * fewer bytes and more loss. The first frame is intra whatever is asked.
 * Returns the bytes written, or -1. info may be NULL. */
LIMG_API int lora_encode(lora_codec_t *codec, const uint8_t *pixels, int intra, float step,
                         uint8_t *out, int capacity, lora_info_t *info);

/* Chooses the step of each frame for a radio that takes "budget" bytes per
 * frame. "queued", in each call, is how many bytes still wait to be sent; it
 * should stay around "target". No frame is below "floor" dB, unless three tries
 * are not enough. */
typedef struct {
    float budget, target, floor;
    float horizon;                  /* frames in which the queue goes back to the target */
    float first;                    /* budgets that an intra frame may take */
    float pace;                     /* largest change of the step from one frame to the next */
    float step, ceiling, size[5];   /* state */
    int32_t tries;
} lora_rate_t;

LIMG_API void lora_rate_start(lora_rate_t *rate, float budget, float target, float floor);
LIMG_API int lora_encode_rate(lora_codec_t *codec, lora_rate_t *rate, const uint8_t *pixels, int intra,
                              int queued, uint8_t *out, int capacity, lora_info_t *info);

/* Needs whole frames, with their real size and in order, as the link below
 * delivers them: a frame that was cut short may give a wrong picture without
 * notice. Returns -1 for a damaged frame; then only an intra frame helps. */
LIMG_API int lora_decode(lora_codec_t *codec, const uint8_t *in, int size, lora_info_t *info);

/* Tells the codec that a frame was lost: the next one must be intra. */
LIMG_API void lora_lost(lora_codec_t *codec);

/* The last frame as the decoder shows it, also in the encoder. Valid until the
 * next call. */
LIMG_API const uint8_t *lora_picture(const lora_codec_t *codec);

/* What the encoder leaves out to be faster: 0 nothing, 1 the mean of two
 * references, 2 also half of the neighbours between pixels, 3 also four
 * vectors. May change at every frame; the decoder does not need to know. */
LIMG_API void lora_set_saving(lora_codec_t *codec, int level);

/* Lets the encoder try its two references at the same time: start_job runs a
 * job in another core and wait returns when it is done. Shared by all codecs,
 * so only one of them may be encoding. NULL, NULL turns it off. */
LIMG_API void lora_set_helper(void (*start_job)(void (*job)(void *), void *), void (*wait)(void));

/* Initial probabilities, for training. Those of the library are the default.
 * lora_set_contexts() changes them for all codecs, from their next intra frame on. */
LIMG_API int lora_context_count(void);
LIMG_API void lora_set_contexts(const uint16_t *contexts, int count);
LIMG_API void lora_get_contexts(const lora_codec_t *codec, uint16_t *contexts);

/* ======================== Link ========================
 *
 * Frames become a sequence of bytes, cut into packets of up to 255 bytes with 2
 * of header. The sender asks, every 16 packets or when it has nothing else to
 * send, which ones came, and sends the others again. The radio must drop packets
 * with errors (hardware CRC). Data goes in one direction only.
 *
 *   data:  [0x50 | ask][number][bytes...]
 *   reply: [0x60][next number expected][map of those after it, 24 bits LE] */
#define LORA_PACKET_MAX  255
#define LORA_REPLY_SIZE  5
#define LORA_FRAME_MAX   4096

typedef struct lora_sender lora_sender_t;
typedef struct lora_receiver lora_receiver_t;

typedef enum {
    LORA_IDLE,      /* nothing to send now */
    LORA_SEND,      /* send the packet */
    LORA_ASK,       /* send it, then listen and call lora_sender_heard() or lora_sender_silence() */
    LORA_DONE,      /* finished, and everything arrived */
    LORA_BROKEN     /* 60 questions in a row without progress */
} lora_action_t;

typedef struct {
    uint32_t packets, again, asks;
} lora_sender_stats_t;

/* One thread may call write, finish and queued while another one calls the
 * rest: the encoder in one core, the radio in the other. */
LIMG_API lora_sender_t *lora_sender_new(void);
LIMG_API void lora_sender_free(lora_sender_t *sender);

/* Queues a frame of up to LORA_FRAME_MAX bytes. Returns 0 if there is no room
 * for it now, 1 if it was queued and -1 if the size is not valid. */
LIMG_API int lora_sender_write(lora_sender_t *sender, const uint8_t *frame, int size);
LIMG_API void lora_sender_finish(lora_sender_t *sender);
LIMG_API int lora_sender_queued(const lora_sender_t *sender);

/* What the radio should do now. A packet that is not full waits 40 ms for more
 * data; milliseconds is any clock that only goes forward. */
LIMG_API lora_action_t lora_sender_next(lora_sender_t *sender, uint32_t milliseconds,
                                        uint8_t packet[LORA_PACKET_MAX], int *size);
/* Returns 0 if the packet is not the answer to the question: keep listening. */
LIMG_API int lora_sender_heard(lora_sender_t *sender, const uint8_t *packet, int size);
LIMG_API void lora_sender_silence(lora_sender_t *sender);
LIMG_API void lora_sender_stats(const lora_sender_t *sender, lora_sender_stats_t *stats);

/* The caller must not run two of these at the same time for one receiver. */
LIMG_API lora_receiver_t *lora_receiver_new(void);
LIMG_API void lora_receiver_free(lora_receiver_t *receiver);

/* Takes a packet from the radio. Returns the bytes of the reply to send at once,
 * or 0 if there is none. */
LIMG_API int lora_receiver_packet(lora_receiver_t *receiver, const uint8_t *packet, int size,
                                  uint8_t reply[LORA_REPLY_SIZE]);
/* Copies the next whole frame and returns its size, 0 if there is none yet, or
 * -1 if the sequence is damaged or the frame does not fit. */
LIMG_API int lora_receiver_frame(lora_receiver_t *receiver, uint8_t *frame, int capacity);

/* ======================== Camera frames through a serial port ========================
 *
 * For a board that gets its frames from a computer. First byte: the largest
 * error e of a pixel, 0 to 63. Pixels become (x + e) / (2e + 1) and are
 * predicted from left, up and up-left, as in JPEG-LS. Then, for every 16 pixels
 * of a row, 3 bits with k and 16 Rice codes. The encoder is in
 * example/lora_camera/host/feed.py. Returns 0, or -1 if the data is damaged. */
LIMG_API int lora_feed_decode(const uint8_t *in, int size, uint8_t *pixels, int width, int height);

#ifdef __cplusplus
}
#endif

#endif /* LIMG_LORA_H */
