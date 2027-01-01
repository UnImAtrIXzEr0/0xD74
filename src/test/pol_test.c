/* DMR polarity proof (dmr_rx.c on_sync): inverted, a downlink's TACT still passes its parity with TS1 and TS2 swapped, so our
 * transmit timing may only use a TACT whose polarity is proven. Here: syncs of a weak signal, most of them lost.   ./pol_test */
#include "../dmr_rx.c"
#include <stdio.h>
#include <stdlib.h>

static dmr_rx_t rx;
static int bad;
static void start(void) { dmr_rx_init(&rx, 0, 0, 0); rx.sync_only = 1; }
/* one trial: both slots, n bursts of 30 ms each; what[slot] 0 idle, 1 voice; inv: received upside down; p: share of syncs heard.
   Returns the bursts at which the TACT would have been believed. *first: ms until the first one, -1 never */
static int trial(int v1, int v2, int inv, double p, int n, int *first)
{
    int i, sure = 0, ph[2] = { (int)(drand48() * 6), (int)(drand48() * 6) };      /* the two calls' superframes are not in step */
    float pol;
    start(); pol = rx.pol; *first = -1;
    for (i = 0; i < n; i++) {
        int voice = i & 1 ? v2 : v1;
        if (voice && ((i >> 1) + ph[i & 1]) % 6) continue;                     /* bursts B..F have no sync */
        if (drand48() >= p) continue;
        on_sync(&rx, 100000u + (uint32_t)i * (FLY_SPACING / 2), voice != inv ? 1 : -1, 1.0f, 1);
        if (rx.pol != pol) break;                                /* found out: the right way round from here on */
        if (rx.pol_ok) { sure++; if (*first < 0) *first = i * 30; }
    }
    return sure;
}
static int worst;                                                /* longest time to the proof, ms */
static double share(int v1, int v2, int inv, double p, double *ms)
{
    int k, f, hit = 0; double s = 0;
    worst = 0;
    for (k = 0; k < 20000; k++) if (trial(v1, v2, inv, p, 83, &f)) { hit++; s += f; if (f > worst) worst = f; }     /* 2.5 s: hook.c WALK_HEARD_MS */
    *ms = hit ? s / hit : -1;
    return hit / 20000.0;
}
int main(void)
{
    static const double P[] = { 1, .7, .5, .3, .2, .1 };
    static const char *const N[] = { "idle + idle", "voice + idle", "voice + voice" };
    int c, i; double ms, w, r;
    srand48(1);
    printf("%-14s %5s  %22s  %s\n", "downlink", "heard", "inverted but believed", "right way round, proven within 2.5 s (mean, longest ms)");
    for (c = 0; c < 3; c++) for (i = 0; i < 6; i++) {
        w = share(c > 0, c > 1, 1, P[i], &ms);
        r = share(c > 0, c > 1, 0, P[i], &ms);
        printf("%-14s %4.0f%%  %21.2f%%  %6.1f%% (%.0f, %d)%s\n", N[c], P[i] * 100, w * 100, r * 100, ms, worst, w > 0.01 ? "  WRONG" : "");
        if (w > 0.01) bad++;
        if (P[i] == 1 && r < 1) { printf("   never proven\n"); bad++; }
    }
    {   /* what pol_data (dmr_rx.c) rests on: upside down (the first bit of every dibit turned) no EMB of a voice burst is
           taken for one, not even with the two errors emb_cc lets through, and no slot type read clean stays one */
        int v, n = 0, m = 0;
        cc_tables();
        for (v = 0; v < 128; v++) n += fec_near(((uint32_t)v << 9 | qr1676_cw[v]) ^ 0xAAAAu, qr1676_cw, 128, 9, 2) >= 0;
        for (v = 0; v < 256; v++) { uint32_t w = ((uint32_t)v << 12 | g2087_cw[v]) ^ 0xAAAAAu; m += g2087_cw[w >> 12] == (w & 0xFFFu); }
        printf("upside down: %d of 128 EMBs pass, %d of 256 slot types stay clean%s\n", n, m, n || m ? "  WRONG" : "");
        bad += n || m;
    }
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
