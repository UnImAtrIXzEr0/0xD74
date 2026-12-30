/* The time-stamp counter wraps every 15.4 s (DSP hook): 15.4 s, 30.9 s ... after our own digital transmission nothing must
 * look like that transmission again. A DMR key-up (its modulator signal is kept), then the same signal received for 40 s
 * with the counter at the radio's pace: the receivers may never pause, and no voice frame may get lost.   ./tsc_test */
#include "../dsp/hook.c"
#include <stdio.h>

uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
#define BLK 139205u                               /* cycles of a 0.5 ms block */
#define TXN 40000                                 /* 20 s on the air */
#define RXN 80000                                 /* 40 s */
static int16_t air[TXN + 64][24];
static int32_t ca[24], cb[24];
static int bad;
static void ck(const char *what, long got, long want)
{
    printf("%-72s %ld %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %ld\n", want); bad++; }
}
static void rx(const int16_t *x)
{
    static int16_t src[24]; int ring, i;
    for (i = 0; i < 24; i++) { cb[i] = x ? -(int32_t)x[i] * 65536 : ((rand() % 4001) - 2000) * 65536; ca[i] = 0; }
    sim_tsc += BLK;
    d74_process(&ring, src);
}
int main(void)
{
    int i, ph = 0, bit = 0;
    long n, holds = 0;
    uint32_t sk, f0, lost = 0, last = 0;
    setenv("SIM_RXM", "1,1", 1);
    dmr_test_channels(ca, cb);
    sim_tsc_step = 0;
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = 1u | 2u << 16 | 1u << 24 | 1u << 28 | 1u << 31; sim_txcfg[2] = 262; sim_txcfg[3] = 2621234;
    for (n = 0; n < 200; n++) rx(0);
    for (n = 0; n < TXN; n++) {                   /* our key-up; the stock RX path keeps running */
        sim_release = 0;
        rx(0);
        for (i = 0; i < 24; i++) { if (ph++ % 10 == 0) bit = rand() & 1; air[n][i] = bit ? 1000 : -1000; }     /* the stock generator */
        d74_txmod_dv_c(NULL, air[n], NULL);
    }
    ck("on the air the receivers pause", skipping[1], 1);
    for (n = 0; n < 200; n++) rx(0);
    ck("  and are back 100 ms after it", skipping[1], 0);
    sk = n_skipped[1];
    f0 = voc_stats.frames_in; last = blocks;
    for (n = 0; n < RXN; n++) {
        rx(air[8000 + n % 28800]);
        if (n_skipped[1] != sk) { printf("   paused %.2f s after the transmission\n", (n + 200) / 2000.0); holds += n_skipped[1] - sk; sk = n_skipped[1]; }
        if (n > 4000) {
            if (voc_stats.frames_in != f0) { f0 = voc_stats.frames_in; if (blocks - last > lost) lost = blocks - last; last = blocks; }
        } else { f0 = voc_stats.frames_in; last = blocks; }
    }
    printf("   voice frames %u, longest gap between two bursts %.0f ms\n", voc_stats.frames_in, lost / 2.0);
    ck("blocks in which the receivers paused afterwards", holds, 0);
    ck("received voice without a hole (> 70 ms)", lost > 140u, 0);
    /* a key-up one turn of the counter after our last block is a new transmission */
    now_ms(); d74_txmod_dv_c(NULL, air[0], NULL);
    { uint32_t t = tx_n, k; for (k = 0; k < 30854u; k++) rx(0);     /* 2^32 / BLK */
      d74_txmod_dv_c(NULL, air[0], NULL); ck("a key-up 15.4 s after the last one counts as a new one", (long)(tx_n - t), 1); }
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
