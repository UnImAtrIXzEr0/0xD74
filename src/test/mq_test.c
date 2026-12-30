/* MMDVM terminal mode, our modes: frames of a long host call through the ARM's queue and the ring for the DSP (cut out of
 * src/arm/mmdvm.c), the host up to a full queue ahead, past the wrap of the 8-bit counters.   ./mq_test   (Linux) */
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#define CMD_DMR_LOST2   0x1B
#define CMD_YSF_LOST    0x21
#define CMD_P25_LOST    0x32
#define CMD_NXDN_LOST   0x41
#include "mq.inc"
int main(void)
{
    int sent = 0, seen = 0, wrong = 0, idle = 0;
    uint8_t rd = 0, seq = 0;
    if (mmap((void *)0x80001000u, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    while (seen < 2000 && idle < 100) {
        uint8_t q[3];
        while (sent < 2000 && mq_space()) { uint8_t f[34] = { 0, (uint8_t)(sent >> 8), (uint8_t)sent }; mq_put(0x1A, f, 34); sent++; }
        idle++;
        if (TQ[5] && TQ[4] != seq) { seq = TQ[4]; rd = 0; }
        if (TQ[6] != rd) {
            const volatile uint8_t *s = TQ + 64u + (rd % TQ_SLOTS) * TQ_SLOT;
            wrong += s[0] != 0x1A || s[1] != 34 || (s[3] << 8 | s[4]) != seen;
            seen++; rd++; idle = 0;
        }
        q[0] = seq; q[1] = rd; q[2] = 0;
        mmdvm_tq_req(q);
    }
    printf("%d frames, %d wrong, %d dropped\n", seen, wrong, (int)mq_cnt[1]);
    return wrong || seen != 2000 || mq_cnt[1];
}
