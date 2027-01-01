/* DMR voice at the edge of reception: a call of random voice frames through an FM channel with noise (fmchan.h) into
 * dmr_rx, the frames that come out compared with what was sent, behind the voice FEC.
 *   dmr_cn_test -cn dB [-seed n] [-ppm p] [-bs]      (-bs: a repeater's sync words, else a radio's)
 *   -inv: received upside down, by a receiver that does not know yet (dmr_rx.c pol_data); -late: the call's start not
 *   heard, voice only; -hdr n: no wake-up bursts and n LC headers (a radio heard direct sends one); -nv n: a call of n voice frames. POL: times the polarity was turned, voice frames up to the first
 *   LC read, header LCs read */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../dmr_rx.h"
#include "../dmr_tx.h"
#include "ambe_xo.h"
#include "fmchan.h"

#define NV 1200
static char sent[NV + 64][49];
static int ns, nr, n_right, n_wrong, n_other; static long n_err, n_e24, n_e25, n_f24, n_all, n_bf, n_f24_played, bf_at_cut, all_at_cut; static int cur_bf;
static uint32_t seed = 1;
static int win = 60;       /* frames ahead a received one is looked for: more where the receiver first has to find the polarity */
static int rnd(void) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) & 1); }
static void vsrc(void *c, char d[49])
{
    (void)c;
    for (int i = 0; i < 49; i++) d[i] = (char)rnd();
    memcpy(sent[ns < NV + 63 ? ns : NV + 63], d, 49); ns++;
}
static void on_voice(void *ctx, char fr[4][24], int burst, int frame)
{
    char d[49];
    int k, best = -1, bd = 99, i;
    (void)ctx; (void)burst; (void)frame;
    {   /* as ambe_xo_bits, and the vocoder's verdict on the frame: bf = bad, it repeats or mutes */
        static xombe_fec fec; static int init;
        uint8_t air[XOMBE_FRAME_BYTES], bits[XOMBE_BITS_BYTES];
        xombe_fec_stats st;
        if (!init) { xombe_fec_init(&fec, XOMBE_DMR); init = 1; }
        ambe_xo_air(fr, air);
        xombe_fec_decode(&fec, air, bits, &st);
        for (i = 0; i < 49; i++) d[i] = (char)((bits[i >> 3] >> (7 - (i & 7))) & 1);
        n_all++; n_bf += st.bf; cur_bf = st.bf;
    }
    for (k = nr; k < ns && k < nr + win; k++) { int dd = 0; for (i = 0; i < 49; i++) dd += d[i] != sent[k][i]; if (dd < bd) { bd = dd; best = k; } }
    if (best < 0 || bd > 12) { n_other++; return; }      /* the empty slot's noise, or a frame beyond recognition */
    n_err += bd;
    for (i = 0; i < 24; i++) n_e24 += d[i] != sent[best][i];
    n_f24 += memcmp(d, sent[best], 24) != 0;
    n_f24_played += !cur_bf && memcmp(d, sent[best], 24) != 0;
    for (i = 24; i < 49; i++) n_e25 += d[i] != sent[best][i];
    if (bd) n_wrong++; else n_right++;
    nr = best + 1;
}
static int n_lc, fr_at_lc = -1;
static void on_lc(void *ctx, int dt, int flco, int fid, uint32_t dst, uint32_t src)
{
    (void)ctx; (void)flco; (void)fid; (void)dst; (void)src;
    if (fr_at_lc < 0) fr_at_lc = (int)n_all;
    n_lc += dt == 1;
}
static int16_t pull1(void *c) { int16_t v; dmr_tx_render((dmr_tx_t *)c, &v, 1); return v; }

int main(int argc, char **argv)
{
    static dmr_tx_t t; static dmr_rx_t rx; static fmchan_t fmc; static rs_t rs;
    double cn = 30, ppm = 0;
    int sd = 1, bs = 0, stopped = 0, i, cut = 0, after = 0, inv = 0, late = 0, nv = NV, hdr = 0; long cut_t = 0;
    int16_t b[24];
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-cn") && i + 1 < argc) cn = atof(argv[++i]);
        else if (!strcmp(argv[i], "-seed") && i + 1 < argc) sd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-ppm") && i + 1 < argc) ppm = atof(argv[++i]);
        else if (!strcmp(argv[i], "-bs")) bs = 1;
        else if (!strcmp(argv[i], "-inv")) { inv = 1; win = 400; }
        else if (!strcmp(argv[i], "-late")) late = 1;
        else if (!strcmp(argv[i], "-hdr") && i + 1 < argc) hdr = atoi(argv[++i]);   /* no wake-up bursts, n LC headers: a radio heard direct sends one */
        else if (!strcmp(argv[i], "-nv") && i + 1 < argc) { nv = atoi(argv[++i]); if (nv > NV) nv = NV; }
        else if (!strcmp(argv[i], "-cut")) cut = 1;      /* the signal is gone in mid-call: noise, and what still comes out */
    }
    seed = 1000u + (uint32_t)sd;
    memset(&t, 0, sizeof t);
    t.src = 1234567; t.dst = 9990; t.cc = 1; t.dup = 1; t.n_wake = 8; t.n_hdr = 3; t.n_term = 2; t.bs_sync = bs;
    t.amp = 1200.0f; t.voice = vsrc;
    if (hdr) { t.n_wake = 0; t.n_hdr = hdr; }
    fmchan_init(&fmc, cn, 1944.0, 1200.0, (uint32_t)sd);
    rs_init(&rs, ppm);
    dmr_tx_start(&t);
    dmr_rx_init(&rx, on_voice, NULL, NULL);
    rx.lc_cb = on_lc;
    for (long nb = 0; nb < 2000L * 80; nb++) {
        if (!stopped && ns >= nv) { dmr_tx_stop(&t); stopped = 1; }
        if (ppm != 0) for (i = 0; i < 24; i++) b[i] = rs_next(&rs, pull1, &t); else dmr_tx_render(&t, b, 24);
        for (i = 0; i < 24; i++) b[i] = fmchan(&fmc, b[i]);
        if (cut && ns >= NV / 2) {
            if (!cut_t) { cut_t = nb; after = n_right + n_wrong + n_other; bf_at_cut = n_bf; all_at_cut = n_all; }
            for (i = 0; i < 24; i++) b[i] = (int16_t)(4000.0 * fmch_gauss(&fmc));
            if (nb - cut_t > 2000 * 3) break;
        }
        if (inv) for (i = 0; i < 24; i++) b[i] = (int16_t)-b[i];
        if (late && ns < 20) for (i = 0; i < 24; i++) b[i] = (int16_t)(4000.0 * fmch_gauss(&fmc));   /* not there yet: noise */
        rx.allow_decode = 1;
        dmr_rx_process(&rx, b, 24);
        if (stopped) { static int tail; if (++tail > 2000 * 2) break; }
    }
    printf("C/N %.1f dB: %d right %d wrong of %d\n", cn, n_right, n_wrong, ns);
    if (cut) { printf("cut: %d frames after the signal went, %ld of %ld called bad by the vocoder\n", n_right + n_wrong + n_other - after, n_bf - bf_at_cut, n_all - all_at_cut); return 0; }
    printf("BER %ld other %d voice syncs %u bursts %u\n", n_err, n_other, rx.n_sync_voice, rx.n_voice_bursts);
    printf("SPLIT %ld %ld %d %ld\n", n_e24, n_e25, n_right + n_wrong, n_f24);
    printf("PLAYED %ld %ld %ld\n", n_f24_played, n_bf, n_all);
    printf("POL %u %d %d\n", rx.n_pol_flips, fr_at_lc, n_lc);
    return 0;
}
