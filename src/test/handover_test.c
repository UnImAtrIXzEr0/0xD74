/* The hand-over of the modulator's samples to the McASP's DMA (src/dsp/hook.c pack_out, spk_prefill): hook.c as it is, the DMA
 * simulated sample by sample. Block n starts at 24 n (+ late), its prefill runs soon after, its pack when the encoder is through,
 * up to a whole block later. What the DMA reads must be the rendered samples in order, whatever the pack's delay. */
#include "../dsp/hook.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
int sim_walk_op(int op) { (void)op; return 1; }
static int bad;
static void ck(const char *what, long got, long want) { printf("%-62s %ld%s\n", what, got, got == want ? "" : "  WRONG"); if (got != want) bad++; }
static int32_t spk[24], mod[24];
static int32_t *fs[16];
#define NB 4000
static int32_t out_m[NB * 24], out_s[NB * 24];
static long t_now;                          /* the DMA's clock: samples read so far */
static void dma_to(long t)                  /* it plays half 1 in even blocks, half 0 in odd ones */
{
    for (; t_now < t && t_now < (long)NB * 24; t_now++) {
        int h = (int)((t_now / 24 + 1) & 1), i = (int)(t_now % 24);
        out_s[t_now] = sim_dma[h][i * 4]; out_m[t_now] = sim_dma[h][i * 4 + 2];     /* word 2: stock pack 0x11815120, -B4[2] <- *(A4 + 28) */
    }
    sim_dma_src = (uint32_t)(((t_now / 24 + 1) & 1) * 384 + (t_now % 24) * 16);
}
/* -> samples out of order: modulator; *sp: speaker */
static long run(int ours, int late_start, int work, int burst, long *sp, long *first)
{
    long n, i, em = 0, es = 0, busy = 0;
    memset(sim_dma, 0, sizeof sim_dma); memset(out_m, 0, sizeof out_m); memset(out_s, 0, sizeof out_s);
    t_now = 0; spk_dly_ok = mod_dly_ok = pf_done = mod_ours = 0; srand(3);
    ((int32_t **)((char *)fs + 24))[0] = spk; ((int32_t **)((char *)fs + 24))[1] = mod;
    for (n = 0; n < NB - 2; n++) {
        long t = n * 24 + (late_start ? rand() % (late_start + 1) : 0), w = n % 20 == 7 ? work : burst;
        if (t < busy) t = busy;                             /* the block before has run over */
        dma_to(t); spk_prefill_tick();
        dma_to(t + w);
        for (i = 0; i < 24; i++) { mod[i] = (int32_t)(n * 24 + i + 1); spk[i] = -mod[i]; }
        mod_ours = ours;
        pack_out(fs, (int)(n & 1)); busy = t + w;
    }
    dma_to((long)NB * 24);
    for (i = 24 * 10; i < (long)(NB - 4) * 24; i++) {       /* rendered in block n, played in n + 1, ours one later */
        if (out_m[i] != i + 1 - 24 - (ours ? 24 : 0)) em++;
        if (out_s[i] != -(i + 1 - 48)) es++;
    }
    if (first) { *first = 0; for (i = 24; i < 48; i++) *first += out_m[i] != 1; }
    *sp = es; return em;
}
int main(void)
{
    long s, f;
    ck("pack in time: modulator samples wrong", run(1, 0, 10, 5, &s, &f), 0); ck("  speaker", s, 0);
    ck("  first block holds its first value", f, 0);
    ck("  blocks counted", mod_cnt[0], NB - 2); ck("  late ones", mod_cnt[1], 0); ck("  lead of the prefill", mod_cnt[3], 24);
    ck("every 20th pack 3 samples late", run(1, 0, 27, 5, &s, 0), 0); ck("  speaker", s, 0);
    ck("  counted as late", mod_cnt[1], 200); ck("  prefills too late", mod_cnt[2], 0);
    ck("  late packs that found wrong samples", mod_cnt[4], 0); { long i, w = 0; for (i = 0; i < 24; i++) w += sim_dma[0][i * 4 + 1] != 0 || sim_dma[1][i * 4 + 1] != 0; ck("  word 1 (the second output) left alone", w, 0); }
    ck("block starts up to 14 samples late, pack up to 22 more", run(1, 14, 22, 8, &s, 0), 0); ck("  speaker", s, 0);
    ck("a pack 20 samples into the next block", run(1, 0, 44, 5, &s, 0), 0); ck("  speaker", s, 0);
    f = run(0, 0, 27, 5, &s, 0); ck("stock path (FM, D-STAR) unchanged: same late packs still show", f > 400 && f < 700, 1);
    f = run(0, 0, 10, 5, &s, 0); ck("  and without late packs no delay added", f, 0);
    f = run(1, 0, 23 + 30, 5, &s, 0); ck("a pack a whole block late: few samples lost, no more", f, 199 * 7); printf("  counted as jumps: %u\n", mod_cnt[4]); ck("  the counter sees them", mod_cnt[4] >= 190 && mod_cnt[4] <= 200, 1);
    /* the delay is taken off the alignment to a repeater's downlink: our first symbol where TX_DL_OFS puts it, and a quick re-key there again */
    {
        int k, w = 0, w2 = 0; uint32_t now = 1000000u, ref = 5000u;
        tx_slot = 2;
        for (k = 0; k < 3000; k++, now += 139204u, ref += 7919u) {
            double at, e;
            tx_phase(ref, now);
            at = ((double)now - ref) / TSC_PER_SYM + 24 / 10.0 + dtx.pre_syms - TX_DL_OFS;
            e = at - 288 * floor(at / 288 + 0.5);                   /* whole symbols: up to one early */
            if (e > 0.01 || e < -1.01) w++;
            {   uint32_t own = now + (uint32_t)(((float)((int32_t)((uint32_t)dtx.pre_syms % 288u) - TX_DL_OFS + 576) + TX_HANDOVER / 10.0f) * TSC_PER_SYM);     /* as tx_align keeps it */
                int p0 = dtx.pre_syms, d; tx_phase(own, now + 20u * (uint32_t)TSC_PER_60MS); d = (dtx.pre_syms - p0 + 288) % 288; if (d > 1 && d < 287) w2++; }
        }
        ck("first symbol where the downlink's phase wants it", w, 0); ck("  a quick re-key keeps the phase", w2, 0);
    }
    printf(bad ? "%d WRONG\n" : "all ok\n", bad); return bad != 0;
}
