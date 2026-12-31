/* Host test for ysf_tx: a V/D mode 2 call rendered to 48 kHz baseband and received by
 * dmr_rx + ysf_rx: header/terminator callsigns, FICH counts, voice bits compared with what was sent.
 *   ysf_tx_test [frames.bin [baseband.wav]]   (frames.bin: 120-byte frames for the MMDVMHost checker) */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../dmr_rx.h"
#include "../ysf_rx.h"
#include "../ysf_tx.h"

#define NV 500                                   /* voice frames sent (100 YSF frames) */
static char sent[NV + 64][49];
static int ns, nr, nmatch, first_ok = -1;
static uint32_t seed = 12345;
static int rnd(void) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) & 1); }

static void vsrc(void *c, char d[49])
{
    (void)c;
    for (int i = 0; i < 49; i++) d[i] = (char)rnd();
    memcpy(sent[ns < NV + 63 ? ns : NV + 63], d, 49); ns++;
}
#include "fmchan.h"
static fmchan_t fmc; static double cn_db = -1; static int cn_seed = 1;     /* -cn dB [-seed n]: through an FM channel with noise */
static int cn_right, cn_wrong, cn_recv; static long cn_e27, cn_e22, cn_muted;
static void vcb(void *c, const char d[49], int e)
{
    (void)c; (void)e;
    if (cn_db >= 0) {   /* frames get lost: the nearest of the next 40 sent; bit errors of the 27 bits sent three times and of the 22 sent once */
        int k, best = -1, bd = 99, i;
        for (k = nr; k < ns && k < nr + 40; k++) { int dd = 0; for (i = 0; i < 49; i++) dd += d[i] != sent[k][i]; if (dd < bd) { bd = dd; best = k; } }
        cn_recv++;
        if (e) cn_muted++;
        if (best < 0 || bd > 14) { cn_wrong++; return; }
        for (i = 0; i < 27; i++) cn_e27 += d[i] != sent[best][i];
        for (i = 27; i < 49; i++) cn_e22 += d[i] != sent[best][i];
        if (bd) cn_wrong++; else cn_right++;
        nr = best + 1;
        return;
    }
    if (nr < ns && !memcmp(d, sent[nr], 49)) { nmatch++; if (first_ok < 0) first_ok = nr; }
    nr++;
}
static int ncall[3]; static char got_src[11], got_dst[11];
static void ccb(void *c, int k, const char *s, const char *d, int g)
{
    (void)c; (void)g;
    if (k >= 0 && k < 3) ncall[k]++;
    if (s) { memcpy(got_src, s, 10); got_src[10] = 0; }
    if (d) { memcpy(got_dst, d, 10); got_dst[10] = 0; }
}
static void wav_hdr(FILE *f, unsigned n)
{
    unsigned v; unsigned short s;
    fwrite("RIFF", 1, 4, f); v = 36 + n * 2; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); fwrite(&s, 2, 1, f);
    v = 48000; fwrite(&v, 4, 1, f); v = 96000; fwrite(&v, 4, 1, f); s = 2; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = n * 2; fwrite(&v, 4, 1, f);
}

/* VW (voice FR mode): random IMBE frames through the modulator and ysf_rx; the FICH order of a Yaesu radio (FN 0 / FT 1
   with 2 voice frames, FN 1 / FT 1, then FN 0 / FT 0) and the radio ID in the first frame's data block; the frames
   built whole (out != 0) equal the ones filled block by block while sending */
static char vsent[NV + 64][88];
static int vns, vnr, vmatch, vseq[8], vnf;
static void isrc(void *c, char d[88])
{
    (void)c;
    for (int i = 0; i < 88; i++) d[i] = (char)rnd();
    memcpy(vsent[vns < NV + 63 ? vns : NV + 63], d, 88); vns++;
}
static void icb(void *c, const char d[88], int e)
{
    (void)c;
    if (vnr < vns && !e && !memcmp(d, vsent[vnr], 88)) vmatch++;
    vnr++;
}
static void vw_setup(ysf_tx_t *t)
{
    memset(t, 0, sizeof *t);
    memcpy(t->src, "N0CALL    ", 10); memcpy(t->dst, "**********", 10); memcpy(t->rid, "AbC12", 5);
    t->n_hdr = 4; t->n_term = 1; t->amp = 8000.0f; t->vw = 1; t->dgid = 35; t->imbe = isrc;
}
static int test_vw(void)
{
    static dmr_rx_t fe; static ysf_rx_t ys; static ysf_tx_t tx, t2;
    static uint8_t fr[(NV + 64) / 5 + 8][120];
    int16_t b[24];
    int fails = 0, stopped = 0, n = 0, seen = 0, k, bad = 0, i;
    uint32_t last = 0;
    seed = 777; vw_setup(&tx);
    memset(got_src, 0, sizeof got_src);
    dmr_rx_init(&fe, 0, 0, 0); ysf_rx_init(&ys, &fe, vcb, ccb, 0); ys.imbe_cb = icb;
    for (i = 0; i < 400; i++) { memset(b, 0, sizeof b); dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys)); }
    ysf_tx_start(&tx);
    for (i = 0; i < 48000 * 30 / 24 && !(tx.phase == YSF_TX_DONE && !tx.live); i++) {
        int s0 = tx.slot, f0 = (int)tx.n_frames;
        if (!stopped && vns >= NV) { ysf_tx_stop(&tx); stopped = 1; }
        ysf_tx_render(&tx, b, 24);
        if ((int)tx.n_frames == f0 && tx.slot > s0 + 1) bad++;          /* at most one IMBE block per call */
        if (tx.slot >= 5 && (int)tx.n_frames != seen && n < (int)(sizeof fr / 120)) { seen = (int)tx.n_frames; memcpy(fr[n++], tx.frame, 120); }
        dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys));
        if (ys.n_fich_ok != last) { last = ys.n_fich_ok; if (ys.fi == 1 && vnf < 8) vseq[vnf++] = ys.dt * 100 + ys.fn * 10 + ys.ft; }
    }
    for (i = 0; i < 600; i++) { memset(b, 0, sizeof b); ysf_tx_render(&tx, b, 24); dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys)); }
    printf("VW: %d frames, %d voice sent, %d received, %d bit-exact; hdr %u term %u vw %u fich bad %u; src '%s' DT/FN/FT",
           n, vns, vnr, vmatch, ys.n_hdr, ys.n_term, ys.n_vw, ys.n_fich_bad, got_src);
    for (i = 0; i < vnf && i < 5; i++) printf(" %d", vseq[i]);
    printf("\n");
    if (vnr != vns || vmatch != vns || vns < NV) { printf("FAIL: VW voice\n"); fails++; }
    if (ys.n_hdr != 4 || ys.n_term != 1 || ys.n_fich_bad || strcmp(got_src, "N0CALL    ") || ys.dgid != 35) { printf("FAIL: VW header\n"); fails++; }
    if (vnf < 4 || vseq[0] != 301 || vseq[1] != 311 || vseq[2] != 300 || vseq[3] != 300) { printf("FAIL: VW FICH order\n"); fails++; }
    if (bad) { printf("FAIL: %d calls filled more than one voice block\n", bad); fails++; }
    /* the same call built whole */
    seed = 777; vns = 0; vw_setup(&t2); ysf_tx_start(&t2);
    for (k = 0; k < n; k++) {
        uint8_t o[120];
        if (k == n - 1) ysf_tx_stop(&t2);
        ysf_tx_next_frame(&t2, o);
        if (memcmp(o, fr[k], 120)) { printf("FAIL: VW frame %d differs\n", k); fails++; break; }
    }
    {   FILE *f = getenv("VW_FRAMES") ? fopen(getenv("VW_FRAMES"), "wb") : 0;      /* for a check by another decoder */
        if (f) { fwrite(fr, 120, (size_t)n, f); fclose(f); }
    }
    return fails;
}

/* V/D mode 1 (received only; the sender is a test build's): the callsigns from FN 0's data channel alone (no header:
   late entry), and every voice frame, 72 bits as DMR's, in the rows the vocoder's FEC decoder takes */
void dmr_ambe72_bits(const char d[49], char out[72]);
static char d1sent[NV + 64][49];
static int d1ns, d1nr, d1match;
static void d1src(void *c, char d[49])
{
    (void)c;
    for (int i = 0; i < 49; i++) d[i] = (char)rnd();
    memcpy(d1sent[d1ns < NV + 63 ? d1ns : NV + 63], d, 49); d1ns++;
}
static void d1cb(void *c, char fr[4][24])
{
    char bits[72], want[4][24];
    unsigned char dib[36];
    (void)c;
    if (d1nr < d1ns) {
        dmr_ambe72_bits(d1sent[d1nr], bits);
        for (int i = 0; i < 36; i++) dib[i] = (unsigned char)(bits[2 * i] << 1 | bits[2 * i + 1]);
        dmr_voice_rows(dib, want);
        if (!memcmp(fr, want, sizeof want)) d1match++;
    }
    d1nr++;
}
static int test_vd1(int skip_hdr, double noise, FILE *ff)
{
    static dmr_rx_t fe; static ysf_rx_t ys; static ysf_tx_t tx;
    int16_t b[24];
    int fails = 0, stopped = 0, i, k, seen = 0;
    FILE *raw = ff && getenv("YSF_VD1_RAW") ? fopen(getenv("YSF_VD1_RAW"), "wb") : 0;   /* the baseband, for hook_sim */
    memset(&tx, 0, sizeof tx); d1ns = d1nr = d1match = 0; seed = 4242;
    memcpy(tx.src, "N0CALL    ", 10); memcpy(tx.dst, "**********", 10);
    tx.n_hdr = 1; tx.n_term = 1; tx.amp = 8000.0f; tx.vd1 = 1; tx.dgid = 12; tx.voice = d1src;
    memset(got_src, 0, sizeof got_src); memset(ncall, 0, sizeof ncall);
    dmr_rx_init(&fe, 0, 0, 0); ysf_rx_init(&ys, &fe, vcb, ccb, 0); ys.fr_cb = d1cb;
    for (i = 0; i < 400; i++) { memset(b, 0, sizeof b); dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys)); }
    ysf_tx_start(&tx);
    for (i = 0; i < 48000 * 30 / 24 && !(tx.phase == YSF_TX_DONE && !tx.live); i++) {
        if (!stopped && d1ns >= NV) { ysf_tx_stop(&tx); stopped = 1; }
        ysf_tx_render(&tx, b, 24);
        if (ff && (int)tx.n_frames != seen) { seen = (int)tx.n_frames; fputc(1, ff); fwrite(tx.frame, 1, 120, ff); }
        if (skip_hdr && tx.n_frames <= 1) memset(b, 0, sizeof b);
        for (k = 0; k < 24; k++) { double u = 0; int q; for (q = 0; q < 12; q++) { seed = seed * 1103515245u + 12345u; u += (seed >> 8 & 0xFFFF) / 65536.0; } b[k] = (int16_t)(b[k] + noise * (u - 6)); }
        if (raw) fwrite(b, 2, 24, raw);
        dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys));
    }
    if (raw) fclose(raw);
    for (i = 0; i < 600; i++) { memset(b, 0, sizeof b); dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys)); }
    printf("V/D mode 1%s, noise %.0f: %d voice sent, %d received, %d bit-exact; hdr %u term %u vd1 %u fich bad %u; src '%s'\n",
           skip_hdr ? " without its header" : "", noise, d1ns, d1nr, d1match, ys.n_hdr, ys.n_term, ys.n_vd1, ys.n_fich_bad, got_src);
    if (noise == 0 && (d1match != d1ns || d1nr != d1ns || ys.n_vd1 != (unsigned)d1ns / 5 || ys.n_other_dt)) { printf("FAIL: V/D mode 1 voice\n"); fails++; }
    if (noise > 0 && (d1nr < d1ns - 10 || d1match < d1nr * 9 / 10)) { printf("FAIL: V/D mode 1 voice with noise\n"); fails++; }
    if (strcmp(got_src, "N0CALL    ") || (skip_hdr && (ys.n_hdr || !ncall[1]))) { printf("FAIL: V/D mode 1 callsign\n"); fails++; }
    return fails;
}

static rs_t rs; static double ppm;
static int16_t pull1(void *c) { int16_t v; ysf_tx_render((ysf_tx_t *)c, &v, 1); return v; }
int main(int argc, char **argv)
{
    static dmr_rx_t fe; static ysf_rx_t ys; static ysf_tx_t tx;
    static int16_t all[48000 * 30];
    unsigned na = 0;
    int16_t b[24];
    int blocks = 0, stopped = 0, fails = 0;
    FILE *ff;
    while (argc > 2 && argv[1][0] == '-') {
        if (!strcmp(argv[1], "-cn")) cn_db = atof(argv[2]); else if (!strcmp(argv[1], "-seed")) cn_seed = atoi(argv[2]); else if (!strcmp(argv[1], "-ppm")) { ppm = atof(argv[2]); rs_init(&rs, ppm); } else break;
        argv += 2; argc -= 2;
    }
    ff = argc > 1 ? fopen(argv[1], "wb") : 0;
    if (cn_db >= 0) { fmchan_init(&fmc, cn_db, 2700.0, 8000.0, (uint32_t)cn_seed); seed = 1000u + (uint32_t)cn_seed; }

    /* frames for the MMDVMHost checker: one pass of the frame builder with its own voice source */
    if (ff) {
        static ysf_tx_t t2; uint8_t fr[120]; int k, n = 0;
        memset(&t2, 0, sizeof t2);
        memcpy(t2.src, "N0CALL    ", 10); memcpy(t2.dst, "**********", 10); t2.dgid = 0;
        t2.n_hdr = 2; t2.n_term = 1; t2.voice = vsrc;
        ysf_tx_start(&t2);
        while ((k = ysf_tx_next_frame(&t2, fr)) != YSF_TX_DONE) {
            fputc(k, ff); fwrite(fr, 1, 120, ff);
            if (++n == 16) ysf_tx_stop(&t2);
        }
        fclose(ff);
        ns = 0; seed = 12345;
    }

    memset(&tx, 0, sizeof tx);
    memcpy(tx.src, "N0CALL    ", 10); memcpy(tx.dst, "**********", 10); tx.dgid = 0;
    tx.n_hdr = 3; tx.n_term = 2; tx.amp = 8000.0f; tx.voice = vsrc;
    dmr_rx_init(&fe, 0, 0, 0); ysf_rx_init(&ys, &fe, vcb, ccb, 0);
    /* 200 ms of silence, the call, 300 ms of silence */
    for (int i = 0; i < 400; i++) { memset(b, 0, sizeof b); dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys)); }
    ysf_tx_start(&tx);
    for (;;) {
        if (!stopped && ns >= NV) { ysf_tx_stop(&tx); stopped = 1; }
        if (ppm != 0) for (int q = 0; q < 24; q++) b[q] = rs_next(&rs, pull1, &tx); else
        ysf_tx_render(&tx, b, 24);
        if (cn_db >= 0) for (int q = 0; q < 24; q++) b[q] = fmchan(&fmc, b[q]);
        if (na + 24 <= sizeof all / 2) { memcpy(all + na, b, sizeof b); na += 24; }
        dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys));
        blocks++;
        if (tx.phase == YSF_TX_DONE && !tx.live) break;
        if (blocks > 48000 * 30 / 24) { printf("FAIL: never finished\n"); return 1; }
    }
    for (int i = 0; i < 600; i++) {
        ysf_tx_render(&tx, b, 24);
        if (na + 24 <= sizeof all / 2) { memcpy(all + na, b, sizeof b); na += 24; }
        dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); while (ysf_rx_service(&ys));
    }
    printf("tx: frames %u voice frames %u (%.2f s)\n", tx.n_frames, tx.n_vframes, blocks * 24 / 48000.0);
    printf("rx: syncs %u fich ok %u bad %u hdr %u term %u vd2 %u csd ok %u bad %u vframes %u vch errs %u\n",
           ys.n_sync, ys.n_fich_ok, ys.n_fich_bad, ys.n_hdr, ys.n_term, ys.n_vd2, ys.n_csd_ok, ys.n_csd_bad,
           ys.n_vframes, ys.n_vch_errs);
    printf("calls: hdr %d late %d term %d src '%s' dst '%s'\n", ncall[0], ncall[1], ncall[2], got_src, got_dst);
    printf("voice: %d of %d sent frames received bit-exact (rx %d, first match at %d)\n", nmatch, ns, nr, first_ok);
    if (cn_db >= 0) {
        printf("C/N %.1f dB: %d right %d wrong of %d\n", cn_db, cn_right, cn_wrong, ns);
        printf("BER %ld %ld %d %ld fich %u %u\n", cn_e27, cn_e22, cn_recv - (cn_wrong - (cn_recv - cn_right - cn_wrong < 0 ? 0 : 0)), cn_muted, ys.n_fich_ok, ys.n_fich_bad);
        return 0;
    }
    if (ys.n_hdr != 3) { printf("FAIL: headers\n"); fails++; }
    if (ys.n_term != 2) { printf("FAIL: terminators\n"); fails++; }
    if (ys.n_fich_bad || ys.n_csd_bad) { printf("FAIL: FICH/CSD errors\n"); fails++; }
    if (strcmp(got_src, "N0CALL    ") || strcmp(got_dst, "**********")) { printf("FAIL: callsigns\n"); fails++; }
    if (nmatch != ns || nr != ns) { printf("FAIL: voice\n"); fails++; }
    if (argc > 2) { FILE *w = fopen(argv[2], "wb"); wav_hdr(w, na); fwrite(all, 2, na, w); fclose(w); }
    fails += test_vw();
    {   /* frames for the MMDVMHost checker: ysf_mmdvm_check frames.bin.vd1 */
        char fn[512]; FILE *f1 = 0;
        if (argc > 1) { snprintf(fn, sizeof fn, "%s.vd1", argv[1]); f1 = fopen(fn, "wb"); }
        fails += test_vd1(0, 0, f1);
        if (f1) fclose(f1);
    }
    fails += test_vd1(1, 0, 0);
    fails += test_vd1(1, 1500, 0);
    printf(fails ? "FAILED\n" : "PASS\n");
    return fails != 0;
}
