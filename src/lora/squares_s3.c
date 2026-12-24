/* squares_s3.c - The comparison of blocks of the motion search with the vector instructions of the ESP32-S3, 16 pixels at a time.
 * Gives the same number as squares() of search.c. Rows have 16 bytes; "mask" leaves out those beyond the block. */

#include "lora/lora_internal.h"

#if LORAI_SIMD_S3

typedef struct { int8_t flip[16], h0[16], h1[16], hb[16], v0[16], v1[16], vb[16], mask[16]; } __attribute__((aligned(16))) constants_t;

LORAI_RAM static const constants_t whole[2] = {
    {.flip = {-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128}, .mask = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1}},
    {.flip = {-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128}, .mask = {-1,-1,-1,-1,-1,-1,-1,-1}}};
static constants_t table[2][4][4];                       /* one for each position between pixels */
void lorai_squares_s3_init(void)                              /* before the two cores start to use it */
{
    for (int k = 0; k < 2; k++) for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        constants_t *c = &table[k][y][x];
        *c = whole[k];
        memset(c->h0, 4 - x, 16); memset(c->h1, x, 16); memset(c->hb, x > 0, 16); memset(c->v0, 4 - y, 16); memset(c->v1, y, 16); memset(c->vb, y > 0, 16);
    }
}

LORAI_HOT int lorai_squares_s3(const uint8_t *s, int w, const uint8_t *q, int u, int n, int fx, int fy)
{
    int sum, rows = n;
    if (!fx && !fy) {
        const int8_t *flip = whole[n == 8].flip, *mask = whole[n == 8].mask;
        __asm__ volatile(
            "ee.vld.128.ip q7, %[f], 0\n ee.vld.128.ip q6, %[m], 0\n ee.zero.accx\n"
            "1:\n"
            "ee.ld.128.usar.ip q0, %[q], 16\n ee.vld.128.ip q1, %[q], -16\n ee.src.q q0, q0, q1\n add %[q], %[q], %[u]\n"
            "ee.ld.128.usar.ip q2, %[s], 16\n ee.vld.128.ip q3, %[s], -16\n ee.src.q q2, q2, q3\n add %[s], %[s], %[w]\n"
            "ee.xorq q0, q0, q7\n ee.xorq q2, q2, q7\n ee.vsubs.s8 q2, q2, q0\n ee.andq q2, q2, q6\n ee.vmulas.s8.accx q2, q2\n"
            "addi %[n], %[n], -1\n bnez %[n], 1b\n"
            "rur.accx_0 %[r]\n"
            : [r] "=&r"(sum), [q] "+r"(q), [s] "+r"(s), [n] "+r"(rows), [f] "+r"(flip), [m] "+r"(mask) : [u] "r"(u), [w] "r"(w) : "memory");
        return sum;
    }
    const constants_t *c = &table[n == 8][fy][fx];
    const uint8_t *t; const void *k; int two = 2;
    __asm__ volatile(
        "ssr %[two]\n ee.zero.accx\n movi %[t], 0\n addi %[n], %[n], 1\n j 2f\n"
        "1:\n"                                                       /* a row of the block against the two last rows of the reference */
        "ee.vld.128.ip q2, %[k], 16\n ee.vmul.s8 q3, q5, q2\n ee.vld.128.ip q2, %[k], 16\n ee.vmul.s8 q4, q0, q2\n ee.vadds.s8 q3, q3, q4\n ee.vld.128.ip q2, %[k], 16\n ee.vadds.s8 q3, q3, q2\n"
        "ee.ld.128.usar.ip q1, %[s], 16\n ee.vld.128.ip q2, %[s], -16\n ee.src.q q1, q1, q2\n add %[s], %[s], %[w]\n"
        "ee.xorq q1, q1, q7\n ee.vsubs.s8 q1, q1, q3\n ee.vld.128.ip q2, %[k], 16\n ee.andq q1, q1, q2\n ee.vmulas.s8.accx q1, q1\n"
        "3:\n ee.orq q5, q0, q0\n"
        "addi %[n], %[n], -1\n beqz %[n], 4f\n"
        "2:\n"                                                       /* a row of the reference, between columns */
        "mov %[k], %[c]\n"
        "addi %[t], %[q], 1\n"
        "ee.ld.128.usar.ip q0, %[q], 16\n ee.vld.128.ip q1, %[q], -16\n ee.src.q q0, q0, q1\n add %[q], %[q], %[u]\n"
        "ee.ld.128.usar.ip q1, %[t], 16\n ee.vld.128.ip q2, %[t], 0\n ee.src.q q1, q1, q2\n"
        "ee.vld.128.ip q7, %[k], 16\n ee.xorq q0, q0, q7\n ee.xorq q1, q1, q7\n"
        "ee.vld.128.ip q2, %[k], 16\n ee.vmul.s8 q0, q0, q2\n ee.vld.128.ip q2, %[k], 16\n ee.vmul.s8 q1, q1, q2\n ee.vadds.s8 q0, q0, q1\n ee.vld.128.ip q2, %[k], 16\n ee.vadds.s8 q0, q0, q2\n"
        "beq %[n], %[all], 3b\n j 1b\n"
        "4:\n rur.accx_0 %[r]\n"
        : [r] "=&r"(sum), [q] "+r"(q), [s] "+r"(s), [n] "+r"(rows), [t] "=&r"(t), [k] "=&r"(k) : [u] "r"(u), [w] "r"(w), [c] "r"(c), [two] "r"(two), [all] "r"(n + 1) : "memory");           /* GCC sets the shift register again before each shift */
    return sum;
}
#endif
