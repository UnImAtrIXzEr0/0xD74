/* P25 voice at the edge of reception: a call of random voice frames through an FM channel with noise (fmchan.h) into
 * dmr_rx / p25_rx, the frames that come out compared with what was sent, behind the voice FEC.
 *   p25_cn_test -cn dB [-seed n] [-ppm p] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../dmr_rx.h"
#include "../p25_rx.h"
#include "../p25_tx.h"
#include "fmchan.h"

#define NV 900                                    /* 50 LDUs, 9 s */
static char sent[NV + 64][88];
static int ns, nr, n_right, n_wrong, n_other; static long n_err, n_f81;
static uint32_t seed = 1;
static void vsrc(void *c, char d[88])
{
    (void)c;
    for (int i = 0; i < 88; i++) { seed = seed * 1103515245u + 12345u; d[i] = (char)((seed >> 16) & 1); }
    d[87] = 0;
    memcpy(sent[ns < NV + 63 ? ns : NV + 63], d, 88); ns++;
}
static void vcb(void *c, const char d[88], int e)
{
    int k, best = -1, bd = 999, i;
    (void)c; (void)e;
    for (k = nr; k < ns && k < nr + 60; k++) { int dd = 0; for (i = 0; i < 87; i++) dd += d[i] != sent[k][i]; if (dd < bd) { bd = dd; best = k; } }
    if (best < 0 || bd > 24) { n_other++; if (getenv("P_DBG")) printf("other at nr %d ns %d e %d bd %d\n", nr, ns, e, bd); return; }
    n_err += bd;
    n_f81 += memcmp(d, sent[best], 81) != 0;
    if (bd) n_wrong++; else n_right++;
    nr = best + 1;
}
static void ccb(void *c, int k, int lcf, uint32_t s, uint32_t d, int nac) { (void)c; (void)k; (void)lcf; (void)s; (void)d; (void)nac; }
static int16_t pull1(void *c) { int16_t v; p25_tx_render((p25_tx_t *)c, &v, 1); return v; }

int main(int argc, char **argv)
{
    static p25_tx_t t; static dmr_rx_t fe; static p25_rx_t pr; static fmchan_t fmc; static rs_t rs;
    double cn = 30, ppm = 0;
    int sd = 1, i, tail = 0;
    int16_t b[24];
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-cn") && i + 1 < argc) cn = atof(argv[++i]);
        else if (!strcmp(argv[i], "-seed") && i + 1 < argc) sd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-ppm") && i + 1 < argc) ppm = atof(argv[++i]);
    }
    seed = 1000u + (uint32_t)sd;
    memset(&t, 0, sizeof t);
    t.src = 1234567u; t.dst = 10u; t.nac = 0x293u; t.voice = vsrc; t.amp = 1200.0f; t.n_pre = 240; t.n_term = 2;
    fmchan_init(&fmc, cn, 1800.0, 1200.0, (uint32_t)sd);
    rs_init(&rs, ppm);
    dmr_rx_init(&fe, 0, 0, 0); fe.dmr_off = 1;
    if (p25_rx_init(&pr, &fe, vcb, ccb, 0) < 0) return 2;
    p25_tx_start(&t);
    for (long nb = 0; nb < 2000L * 40 && tail < 1000; nb++) {
        if (ns >= NV && t.phase == P25_TX_LDU) p25_tx_stop(&t);
        if (t.phase == P25_TX_DONE && !t.live) tail++;
        if (ppm != 0) for (i = 0; i < 24; i++) b[i] = rs_next(&rs, pull1, &t); else p25_tx_render(&t, b, 24);
        for (i = 0; i < 24; i++) b[i] = fmchan(&fmc, b[i]);
        dmr_rx_process(&fe, b, 24); p25_rx_block(&pr); p25_rx_service(&pr);
    }
    printf("C/N %.1f dB: %d right %d wrong of %d\n", cn, n_right, n_wrong, ns);
    if (getenv("P_DBG")) printf("hdu %u ldu1 %u ldu2 %u tdu %u tdulc %u other %u imbe %u; tx frames %u\n", pr.n_hdu, pr.n_ldu1, pr.n_ldu2, pr.n_tdu, pr.n_tdulc, pr.n_other, pr.n_imbe, t.n_frames);
    printf("SPLIT %ld 0 %d %ld\n", n_err, n_right + n_wrong, n_f81);
    printf("BER %ld other %d syncs %u nid ok %u bad %u fly %u tadj %u\n", n_err, n_other, pr.n_sync, pr.n_nid_ok, pr.n_nid_bad, pr.n_fly, pr.n_tadj);
    return 0;
}
