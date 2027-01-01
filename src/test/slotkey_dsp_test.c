/* Test firmware for the DMR slot rhythm, DSP side (src/dsp/hook.c, SLOTKEY): a key-up the ARM marks (TXCFG word 15 = 2) is a plain
 * carrier, ends as usual, and leaves nothing behind for the next one.   ./slotkey_dsp_test */
#include "../dsp/hook.c"
#include "../dmr_rrc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
static int drops;
int sim_walk_op(int op) { if (op == WOP_DROP) drops++; return 1; }
static int stop_at, denied_ms;
static int bad;
static void ck(const char *what, int got, int want)
{
    printf("%-78s %d %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %d\n", want); bad++; }
}
static int peak, done_ms, walks;
static uint32_t id = 1234567;
static void keyup(uint32_t mode, uint32_t deny)
{
    int n, i;
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = mode; sim_txcfg[2] = 262; sim_txcfg[3] = id;
    sim_txcfg[12] = sim_txcfg[13] = 433550000u; sim_txcfg[15] = deny;
    sim_release = 0; peak = 0; done_ms = 0; walks = 0; drops = 0; denied_ms = 0;
    sim_tsc += 139204600u; tx_n = 0;
    for (n = 0; n < 8000; n++) {                 /* 4 s, released after 3 s */
        int16_t o[24];
        for (i = 0; i < 24; i++) o[i] = (int16_t)(i & 8 ? 3000 : -3000);     /* the stock's D-STAR */
        if (n == 6000) sim_release = 1;
        sim_tsc += 139204u;
        if (stop_at && n == stop_at) sim_txcfg[15] |= 4u;
        tx_common(o, 1);
        walk_tick();
        if (walk_st == W_DENY && !denied_ms) denied_ms = 1 + n / 2;
        for (i = 0; i < 24; i++) { int v = o[i] < 0 ? -o[i] : o[i]; if (v > peak) peak = v; }
        if (walk_st != W_OFF) walks++;
        if (tx_rel_back && !done_ms) done_ms = n / 2 - 3000;
        if (tx_rel_back) break;
    }
}
#define MARK (2u | 8600u << 8)
/* the curve: blocks of 0.5 ms with a jittering call, the ARM's plan written half a period ahead, as slotkey.c does */
static double worst_hz, mean_err; static int n_out;
static void curve_run(int shift_us, int jitter, uint32_t start)
{
    double t0 = start, err = 0; int n, i, m = 0;
    int16_t *tab = (int16_t *)(sim_skc + 16);
    double T = 92800.0 * 60, on = t0 + 92800.0 * 40;
    sim_skc[0] = SKC_MAGIC; sim_skc[1] = (uint32_t)((uint64_t)on % SK_ROUND); sim_skc[2] = (uint32_t)shift_us;
    for (i = 0; i < SKC_N; i++) tab[i] = (int16_t)(i < 15 ? 300 - 20 * i : 0);
    sk_clk_ok = 0; worst_hz = 0; n_out = 0;
    for (n = 0; n < 4000; n++) {
        int16_t o[24]; double t = t0 + n * 46400.0 + 100;
        if (t > on + T / 2) { on += T; sim_skc[1] = (uint32_t)((uint64_t)on % SK_ROUND); }
        sim_tim = (uint32_t)((uint64_t)(t + (n && jitter ? rand() % jitter : 0)) % SK_ROUND);
        for (i = 0; i < 24; i++) o[i] = 3000;
        sk_out(o);
        for (i = 0; i < 24; i++) {
            double x = (t + (i + 24) * 92800.0 / 48 - on) / 23200.0 - shift_us / 250.0, w = 0, e;
            if (x < -120) x += T / 23200.0;                 /* the burst before this plan */
            if (x > 120) x -= T / 23200.0;
            if (x >= 0 && x < SKC_N - 1) { int k = (int)x; w = tab[k] + (x - k) * (tab[k + 1] - tab[k]); }
            e = o[i] * 1200.0 / 2453 - w; if (e < 0) e = -e;
            if (o[i]) n_out++;
            if (n > 200 && !(x > -0.5 && x < 0.5)) { if (e > worst_hz) worst_hz = e; err += e; m++; }
        }
    }
    mean_err = err / m;
}
/* SKO_MOD: the call on the air, the start of every burst announced. The announced time must hit the symbols: matched filter, levels, sync */
static int16_t rec[8000 * 24]; static double sym_err, at_last; static int n_b, n_sync, n_late, n_out_slot, n_none;
/* levels and sync words at the announced samples */
static int skip_a, skip_b;
static void sym_check(const double *at, int nb)
{
    int i, k;
    at_last = nb ? at[nb - 1] : 0; sym_err = 0; n_b = nb; n_sync = 0; n_out_slot = 0;
    n_none = sim_skc[50] == 0xFFFFFFFFu;
    for (k = 0; k < nb; k++) {
        if (at[k] + 1320 > skip_a && at[k] < skip_b) continue;
        double lv[132], a3 = 0; int m = 0; uint64_t sy = 0;
        for (i = 0; i < 132; i++) {
            int c = (int)(at[k] + 5 + 10 * i + 0.5), j; double v = 0;
            for (j = 0; j < DMR_RRC_NTAPS; j++) if (c - 40 + j >= 0 && c - 40 + j < 8000 * 24) v += dmr_rrc_taps[j] * rec[c - 40 + j];
            lv[i] = v; if (i >= 54 && i < 78) { a3 += v < 0 ? -v : v; m++; sy = sy << 2 | (v < 0 ? 3u : 1u); }
        }
        a3 /= m;
        if (sy == 0x7F7D5DD57DFDull || sy == 0xD5D7F77FD757ull) {
            n_sync++;
            for (i = 0; i < 132; i++) { double e = lv[i] / a3 * 3, d = 9; int q; for (q = -3; q <= 3; q += 2) { double x = e - q; if (x < 0) x = -x; if (x < d) d = x; } if (d > sym_err) sym_err = d; }
        }
        for (i = (int)at[k] + 1320 + 60; i < (int)at[k] + 2880 - 60 && i < 8000 * 24; i++) if (rec[i] > 400 || rec[i] < -400) n_out_slot++;
    }
}
static void mod_run(uint32_t deny, int rel_at, uint32_t tim0)
{
    int n, i, nb = 0; static double at[200]; double last = -1;
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = 1u | 1u << 24 | 1u << 28 | 1u << 29 | 2u << 16; sim_txcfg[2] = 262; sim_txcfg[3] = id;
    sim_txcfg[12] = sim_txcfg[13] = 433550000u; sim_txcfg[15] = deny; sim_release = 0; sim_tsc += 139204600u; tx_n = 0; drops = 0;
    for (n = 0; n < 8000; n++) {
        int16_t *o = rec + 24 * n;
        for (i = 0; i < 24; i++) o[i] = (int16_t)(i & 8 ? 3000 : -3000);
        if (n == rel_at) sim_release = 1;
        sim_tsc += 139204u; sim_tim = (uint32_t)((tim0 + (uint64_t)n * 46400u) % SK_ROUND);
        tx_common(o, 1);
        if (sim_skc[50] < SK_ROUND) {
            double a = (double)sk_diff((int)sim_skc[50], (int)sim_tim); if (a < 0) a += SK_ROUND;
            a = a * 3 / 5800 + 24. * n - 24;                     /* the sample at which it says the symbol begins; a block goes out one later (pack_out) */
            if (last < 0 || a > last + 100) { if (nb < 200) at[nb++] = a; if (last >= 0 && !(a - last > 2879 && a - last < 2881)) n_late += 1000; last = a; }
            else if (a - last > 1 || a - last < -1) n_late++;
        }
    }
    sym_check(at, nb);
}
/* bit 4: the call in time with a downlink. Time in TSC ticks since a start; both timers from it. The downlink's bursts come in through the
   calls' jitter as d74_process times them; the announced first symbol + delays + 77.5 symbols must be on the grid of its own timeslot */
static double al_err, al_max; static int al_sent, al_deny; static uint64_t abs_t;
static double al_u(void)                                        /* the announced time, absolute */
{
    double d = (double)sk_diff((int)sim_skc[50], (int)((abs_t / 3) % SK_ROUND));
    if (d < 0) d += SK_ROUND;
    return (double)abs_t + 3 * d;
}
static int jam_n; static double al_at[200]; static int al_nb;      /* jam_n: the calls come 1 ms late for that long, none lost */
static int cut_at, cut_n, al_after; static double al_end_max, al_cut_max;      /* cut_n calls lost at call cut_at, the announced time at its worst later than al_after calls behind it */
static double al_ppm; static int al_mute = 0, al_load = 0, al_lose = 0, al_rxl = 0, al_late = 294;       /* DSP clock against the samples, as if 33 ppm were 0; bursts without a readable TACT at the end */
static void al_run(int slot, double ts2, int nb, int age, double wobble_us, int us, int live_at)
{
    int n, i, j; double T = 24 * 5800.19 * (1 + al_ppm * 1e-6), P = 120 * T, start = (double)abs_t + 1e6, t_call; const double US = 278.4;
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = 1u | 1u << 24 | 1u << 28 | 1u << 29 | (uint32_t)slot << 16; sim_txcfg[2] = 262; sim_txcfg[3] = id;
    sim_txcfg[12] = sim_txcfg[13] = 433550000u; sim_txcfg[15] = MARK | 8u | 16u; sim_release = 0; tx_n = 0; drops = 0;
    ch_hz[0] = ch_hz[1] = 433550000u; dl_ok[0] = dl_ok[1] = 0; al_n[0] = al_n[1] = 0;
    sim_skc[5] = us ? 0x414C0000u | (uint32_t)(us & 0xFFFF) : 0; if (!us) us = AL_DELAY_US; sim_skc[7] = 0; sim_skc[50] = SKC_MAGIC; sim_skc[57] = 0;
    for (n = 0; n < 6000; n++) {                                /* receive, 3 s: a TS2 burst at ts2 + k x 60 ms, TS1 between them */
        uint32_t c; t_call = start + n * T + (rand() % 100) * US + (al_load && n >= 6000 - al_load ? al_late * US : 0);      /* a voice is being decoded: every call late */
        if (al_rxl && n >= 5400 && n % 97 < 1 + n % 2) continue;             /* calls lost while a voice is heard */
        abs_t = (uint64_t)t_call; sim_tsc = (uint32_t)abs_t; now_ms(); c = rx_clock(sim_tsc);
        for (j = 0; j < 2; j++) {
            double k0 = start + ts2 + j * P / 2, a = start + n * T, k = (a - k0) / P; int q = (int)k; double at = k0 + q * P;
            if (k >= 0 && at > a - T && at <= a && n >= 6000 - 60 * nb) {                 /* its sync ended in this block */
                uint32_t ts = c - (uint32_t)(a - at + (rand() % 3 - 1) * 5800.19 / 2 + (rand() % 2 ? wobble_us : -wobble_us) * US);
                if (n >= 6000 - al_mute) al_sync(0, ts + (rand() % 9 ? 0u : 1000000u), now_ms());      /* one in nine is none */
                else { dl_last_ms[0] = now_ms(); dl_ok[0] = 1; al_put(0, j ? ts + (uint32_t)(AL_BLK * 60.0f) : ts, dl_last_ms[0]); }
            }
        }
    }
    start += 6000 * T;
    start += age * 1000. * US; al_err = al_max = al_end_max = al_cut_max = 0; al_sent = 0; al_deny = -1;
    uint64_t last_t = 0; al_nb = 0; memset(rec, 0, sizeof rec);
    for (n = 0; n < 3000; n++) {
        int16_t *o = rec + 24 * n; if (cut_n && n >= cut_at && n < cut_at + cut_n) continue; if (al_lose && n && n < 40 && (n * 7 + al_lose) % 20 < 3) continue;        /* lost, the receiver still has the time */
        for (i = 0; i < 24; i++) o[i] = (int16_t)(i & 8 ? 3000 : -3000);
        abs_t = (uint64_t)(start + n * T + (rand() % 40) * US + (al_load && n > 100 && n < 700 ? al_late * 0.8 * US : 0) + (n >= cut_at && n < cut_at + jam_n ? 1000 * US : 0)); if (jam_n && n && abs_t < last_t + 14000u) abs_t = last_t + 14000u; last_t = abs_t; sim_tsc = (uint32_t)abs_t; sim_tim = (uint32_t)((abs_t / 3) % SK_ROUND);
        if (n >= live_at) sim_skc[7] = 1;
        tx_common(o, 1); walk_tick();
        if (walk_st == W_DENY && al_deny < 0) al_deny = n;
        if (sim_skc[50] < SK_ROUND) {
            double a = (al_u() - start) / T * 24 - 24;
            if (!al_nb || a > al_at[al_nb - 1] + 1000) { if (al_nb < 200) al_at[al_nb++] = a; } else al_at[al_nb - 1] = a;      /* its last word counts */
            double g0 = start - age * 1000. * US - 6000 * T + ts2 + (slot == 1 ? P / 2 : 0), e = al_u() + us * US + 77.5 * T / 2.4 - g0, r;
            r = e / P; r -= (double)(long long)r; if (r > .5) r -= 1; if (r < -.5) r += 1;
            r *= P / US; if (!al_sent) al_err = r; al_sent++; if (r < 0) r = -r; if (r > al_max) al_max = r; if (cut_n && n >= cut_at && r > al_cut_max) al_cut_max = r; if (cut_n && n > cut_at + al_after && r > al_end_max) al_end_max = r;
        }
    }
    abs_t += 200000000u;
}
int main(void)
{
    uint32_t dmr = 1u | 1u << 24 | 1u << 28 | 1u << 29 | 2u << 16;
    sim_tsc_step = 0; sim_tsc = 1000; sim_skc[0] = SKC_OFF;
    keyup(dmr | 1u << 31, MARK);
    ck("marked DMR key-up, simplex channel: highest sample", peak, 0);
    ck("  the release still ends it within 200 ms", done_ms > 0 && done_ms <= 200, 1);
    keyup(dmr, MARK);
    ck("marked DMR key-up, repeater channel: highest sample", peak, 0);
    ck("  no walk", walks, 0);
    keyup(dmr | 1u << 31, 0);
    ck("ordinary DMR key-up after it: modulated", peak > 1000, 1);
    keyup((dmr & ~255u) | 2u, MARK);
    ck("marked, but the target became YSF: silent", peak, 0); ck("  and asked to end at once, ms", denied_ms, 1); ck("  the ARM is asked", drops > 0, 1);
    keyup((dmr & ~255u) | 2u, 0);
    ck("YSF after it: modulated", peak > 10000, 1); ck("  no end asked for", drops, 0);
    keyup(dmr & ~255u, MARK);
    ck("marked, but the target became D-STAR: silent", peak, 0); ck("  and asked to end", drops > 0, 1);
    keyup(dmr & ~255u, 0);
    ck("D-STAR after it: the stock's samples untouched", peak, 3000); ck("  no end asked for", drops, 0);
    id = 0; keyup(dmr, MARK); ck("marked, no DMR ID: silent", peak, 0); id = 1234567;
    keyup(dmr, 2u | 1600u << 8);
    ck("own limit of 1.6 s without any help from the ARM, ms", denied_ms, 1601); ck("  asks until it is off (every 20 ms)", drops > 40, 1); ck("  silent to the end", peak, 0);
    stop_at = 1000; keyup(dmr, MARK); stop_at = 0;
    ck("the ARM asks for the end at 500 ms: passed on within 5 ms", denied_ms >= 500 && denied_ms <= 506, 1);
    keyup(dmr, 1);
    ck("ordinary refusal (polite check) as before: ended at once", denied_ms, 1);
    {   /* voice still queued when we key up: played out until it has faded, then dropped */
        char fr[4][24]; int16_t o[24]; int k, n0, a1, a2, h;
        memset(fr, 0, sizeof fr); voc_init(); for (k = 0; k < 8; k++) voc_push_frame(fr); for (k = 0; k < 150; k++) voc_block(o, 0);
        tx_on = 1; tx_kind = 1; tx_blocks = 20; tx_last_tsc = read_tsc(); sim_voice_gone = 0; h = m17_tx_hold(); a1 = voc_block(o, 0);
        sim_voice_gone = 1; n0 = (int)voc_stats.frames_prepared; m17_tx_hold(); a2 = 0; for (k = 0; k < 400; k++) a2 |= voc_block(o, 0);
        ck("queued voice at key-up: held, still playing while it fades", h && a1, 1); ck("  then dropped, nothing decoded any more", a2 || n0 != (int)voc_stats.frames_prepared, 0);
        tx_on = 0; sim_voice_gone = 0; voc_init();
    }
    keyup(dmr | 1u << 31, 0);
    ck("ordinary DMR after all that: modulated, never ended", peak > 1000 && !drops, 1);
    curve_run(0, 0, 5000); ck("curve, even calls: worst error away from its step, Hz", (int)(worst_hz + .5) <= 2, 1); ck("  something is sent", n_out > 1000, 1);
    curve_run(-3000, 0, 9000000); ck("curve 3 ms before the switch-on, timer going round: the same", (int)(worst_hz + .5) <= 2, 1);
    curve_run(1500, 9280, 700); printf("  worst %.1f Hz, mean %.2f\n", worst_hz, mean_err); ck("calls up to 100 us late at random: within 10 Hz", worst_hz < 10, 1);
    { int k; double T = 92800.0 * 60, on = 92800.0 * 5;         /* points 500 us apart: twice as slow */
      int16_t *tab = (int16_t *)(sim_skc + 16); int16_t o[24]; double w = 0;
      (void)T; for (k = 0; k < SKC_N; k++) tab[k] = (int16_t)(10 * k);
      sim_skc[0] = SKC_MAGIC; sim_skc[1] = (uint32_t)on; sim_skc[2] = 0; sim_skc[4] = 500; sk_clk_ok = 0;
      for (k = 0; k < 40; k++) { double t = 100 + k * 46400.0, x; sim_tim = (uint32_t)t; sk_out(o); x = (t + 46400.0 - on) / 46400.0; if (x > 0) { double e = o[0] * 1200.0 / 2453 - 10 * x; if (e < 0) e = -e; if (e > w) w = e; } }
      ck("points 500 us apart: error under 1 Hz", w < 1, 1); sim_skc[4] = 0; }
    sim_skc[1] = 0xFFFFFFFFu; { int16_t o[24]; int s = 0; for (int i = 0; i < 24; i++) o[i] = 3000; sk_out(o); for (int i = 0; i < 24; i++) s |= o[i]; ck("clock stopped: silent", s, 0); }
    sim_skc[0] = SKC_OFF; sk_clk_ok = 0; sim_skc[1] = sim_tim; { int16_t o[24]; int s = 0; for (int i = 0; i < 24; i++) o[i] = 3000; sk_out(o); for (int i = 0; i < 24; i++) s |= o[i]; ck("no curve loaded: silent", s, 0); }
    sim_skc[0] = SKC_OFF; keyup(dmr, MARK); ck("no boost marker: not ended", denied_ms, 0);
    sim_skc[3] = 1; keyup(dmr, MARK); ck("boost marker left standing: ended after, ms", denied_ms >= 5 && denied_ms <= 7, 1); ck("  the ARM is asked", drops > 0, 1);
    sim_skc[3] = 0; keyup(dmr, MARK); ck("  and the next key-up is free of it", denied_ms, 0);
    sim_skc[0] = SKC_OFF; sim_skc[3] = 0; sim_skc[6] = 0x48500001u;     /* compensation off: the bare signal */
    mod_run(MARK | 8u, 6000, 12345);
    printf("  %d bursts announced, %d with a sync word, worst symbol %.3f of 2\n", n_b, n_sync, sym_err);
    ck("sent for real: bursts announced in 3 s", n_b >= 48 && n_b <= 56, 1); ck("  sync words where they belong (headers, every sixth voice burst, end)", n_sync >= 17, 1);
    ck("  every symbol is on its level at the announced time", sym_err > 0 && sym_err < 0.35, 1);
    ck("  announced times steady, 60 ms apart", n_late, 0); ck("  nothing but the settling carrier between the bursts", n_out_slot, 0); ck("  after the end no burst is announced", n_none, 1);
    ck("  compensation switched off over USB", sk_hpc == 0.0f, 1); sim_skc[6] = 0;
    { int i; int16_t *tab = (int16_t *)(sim_skc + 16); for (i = 0; i < SKC_N; i++) tab[i] = 200; sim_skc[0] = SKC_MAGIC; sim_skc[1] = 0xFFFFFFFFu; sim_skc[4] = 250;
      static int16_t ref[8000 * 24]; mod_run(MARK | 8u, 6000, 12345); memcpy(ref, rec, sizeof ref); mod_run(MARK | 8u, 6000, 12345); ck("  as built: 65 ms", sk_hpc == 65.0f, 1);
      ck("  a curve with the clock stopped changes nothing", memcmp(ref, rec, sizeof ref), 0);
      sim_skc[1] = 9280000u - 5000000u; mod_run(MARK | 8u, 6000, 12345);
      { int d = 0, m = 0; for (i = 0; i < 8000 * 24; i++) { int e = rec[i] - ref[i]; if (e) { m++; if (e < 408 || e > 410) d++; } } ck("  with it running: 200 Hz on top of the call", m > 1000 && !d, 1); if (d) printf("  %d of %d\n", d, m); }
      sim_skc[0] = SKC_OFF; }
    sim_skc[6] = 0x48500000u + 51; mod_run(MARK | 8u, 6000, 12345); ck("  and set to 51 ms", sk_hpc == 51.0f, 1); sim_skc[6] = 0;
    mod_run(MARK, 6000, 12345); { int i, m = 0; for (i = 0; i < 8000 * 24; i++) m |= rec[i]; ck("without it: a plain carrier, nothing announced", m || n_b, 0); }
    keyup(dmr | 1u << 31, 0); ck("ordinary DMR after it: modulated", peak > 1000 && !sk_mod, 1);
    { static int16_t a[8000 * 24], z[8000 * 24]; int i, d = 0; int16_t *tab = (int16_t *)(sim_skc + 16);
      sim_skc[1] = 9280000u - 5000000u; mod_run(MARK | 8u, 6000, 12345); memcpy(z, rec, sizeof z);
      for (i = 0; i < SKC_N; i++) tab[i] = sk_hz0[i];
      sim_skc[2] = 0; sim_skc[4] = 100; sim_skc[0] = SKC_MAGIC; mod_run(MARK | 8u, 6000, 12345); memcpy(a, rec, sizeof a);
      for (i = 0; i < SKC_N; i++) tab[i] = 1000;
      sim_skc[2] = 5000; sim_skc[4] = 250; sim_skc[0] = 0x12345678u; mod_run(MARK | 8u, 6000, 12345);
      for (i = 0; i < 8000 * 24; i++) d += a[i] != z[i];
      ck("nothing loaded after power-on: the built-in curve, as if loaded", memcmp(a, rec, sizeof a), 0); ck("  and it does something", d > 100, 1);
      sim_skc[0] = SKC_OFF; mod_run(MARK | 8u, 6000, 12345); memcpy(a, rec, sizeof a); sim_skc[0] = 0; mod_run(MARK | 8u | 32u, 6000, 12345);
      ck("the PLL's fast mode goes over the edge (bit 5): the built-in curve stays out", memcmp(a, rec, sizeof a), 0);
      sim_skc[0] = SKC_OFF; sim_skc[1] = 0xFFFFFFFFu; sim_skc[2] = sim_skc[4] = 0; }
    { int k, w1 = 0, w2 = 0, first = 99999, last = 0; double m = 0, me = 0;
      for (k = 0; k < 200; k++) {
          int sl = 1 + k % 2; al_run(sl, (rand() % 16000) * 1000., 8, 150 + rand() % 200, 0, 0, 200 + rand() % 400);
          if (!al_sent || sim_skc[57] % 256 != 1) { w1++; continue; }
          if (al_max > m) m = al_max;
          me += al_err < 0 ? -al_err : al_err;
          if ((int)sim_skc[60] < first) first = (int)sim_skc[60];
          if ((int)sim_skc[60] > last) last = (int)sim_skc[60];
          if (al_deny >= 0) w2++;
      }
      printf("  worst %.1f us, mean %.1f us, waited %d .. %d samples\n", m, me / 200, first, last);
      ck("in time with a downlink, 200 calls at any phase, TS1 and TS2: none missing", w1, 0); ck("  none refused", w2, 0); ck("  worst over 1.5 s within 60 us (calls up to 100 us late at random), start within 10 us on average", m < 60 && me / 200 < 10, 1);
      ck("  the wait is 60 .. 120 ms", first >= 2880 && last <= 5760, 1);
      al_run(2, 3e6, 8, 150, 0, 3000, 300); ck("  another sum of delays over USB", al_sent && al_max < 40, 1);
      al_run(2, 3e6, 8, 150, 0, -3000, 300); ck("  also a negative one", al_sent && al_max < 40, 1);
      al_run(2, 3e6, 0, 150, 0, 0, 300); ck("no downlink: refused, nothing announced", al_sent == 0 && al_deny >= 0, 1); ck("  reason", sim_skc[57] & 255, 2);
      al_run(2, 3e6, 8, 1900, 0, 0, 1900); ck("last heard 1.9 s before PTT, 0.95 s until the ARM is ready: in time", al_sent && al_max < 40, 1); printf("  %.1f us\n", al_max);
      al_mute = 4500; m = 0; w1 = 0; for (k = 0; k < 50; k++) { al_run(1 + k % 2, (rand() % 16000) * 1000., 90, 300, 0, 0, 300); if (!al_sent) w1++; if (al_max > m) m = al_max; }
      al_mute = 0; printf("  %.1f us\n", m); ck("2.2 s of syncs without a readable TACT, one in nine beside the grid: in time, 50 calls", !w1 && m < 40, 1);
      for (al_ppm = -60; al_ppm < 61; al_ppm += 120) { al_blk = 0; al_run(1, 3e6, 8, 300, 0, 0, 300); al_run(2, 3e6, 8, 1500, 0, 0, 900); printf("  %.1f us\n", al_max); ck("DSP clock 60 ppm off: measured, in time", al_sent && al_max < 40, 1); }
      al_ppm = 0; al_blk = 0;
      for (al_ppm = -50; al_ppm < 51; al_ppm += 50) {
        double T = 24 * 5800.19 * (1 + al_ppm * 1e-6), t0 = (double)abs_t + 4e9, lo = 1e9, hi = -1e9, e, me1 = 0; int n, lg = 0, left = 0, nl = 0, since = 0; al_blk = 0;      /* long calls: 3 .. 12 s late by 0.1 ms, then not; now and then a block really lost */
        for (n = 0; n < 240000; n++) {
            if (!left--) { lg = !lg; left = 6000 + rand() % 18000; }
            if (rand() % 12000 == 0) { nl++; since = 0; continue; }
            since++;
            abs_t = (uint64_t)(t0 + n * T + (rand() % 20 + (lg ? 100 : 0)) * 278.4); sim_tsc = (uint32_t)abs_t; now_ms();
            e = (double)(int32_t)(rx_clock(sim_tsc) - (uint32_t)(uint64_t)(t0 + n * T)) / 278.4;
            if (n < 40000) continue;                    /* 20 s to learn */
            if (al_blk < lo) lo = al_blk;
            if (al_blk > hi) hi = al_blk;
            if (!lg && left < 5000 && since > 16) { me1 = e < -me1 ? -e : e > me1 ? e : me1; } }
        printf("  120 s, %+.0f ppm, %d blocks lost: clock %+.1f .. %+.1f ppm off, %.1f us at most after 0.5 s without load\n", al_ppm, nl, (lo / T - 1) * 1e6, (hi / T - 1) * 1e6, me1);
        ck("transmissions of many seconds: clock within 5 ppm", lo > T * (1 - 5e-6) && hi < T * (1 + 5e-6), 1); ck("  blocks within 25 us", me1 < 25, 1);
        w1 = 0; m = 0; for (k = 0; k < 40; k++) { al_load = k & 1 ? 400 + rand() % 5000 : 0; al_late = 60 + rand() % 90; al_rxl = k & 2; al_lose = k & 4 ? k : 0;
                                                  al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 300); if (!al_sent) w1++; if (al_max > m) m = al_max; }
        al_load = al_rxl = al_lose = 0; al_late = 294; printf("  then 40 calls, every mix of load and lost blocks: %.1f us, %+.1f ppm\n", m, (al_blk / T - 1) * 1e6); ck("  all in time", !w1 && m < 50, 1); }
      al_ppm = 0; al_blk = 0; for (k = 0; k < 12; k++) al_run(1, 3e6, 8, 300, 0, 0, 300);
      al_run(2, 3e6, 8, 150, 0, 0, 300); m = 0; w1 = 0; al_load = 2400;
      for (k = 0; k < 50; k++) { al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 150, 0, 0, 300 + rand() % 300); if (!al_sent) w1++; if (al_max > m) m = al_max; }
      al_load = 0; printf("  %.1f us\n", m); ck("every call 0.29 ms late for 1.2 s before PTT and 0.23 ms for 0.3 s after it: in time, 50 calls", !w1 && m < 50, 1);
      { double lo = 1e9, hi = -1e9, me1 = 0; int lk; w1 = 0; m = 0;
        for (k = 0; k < 40; k++) { al_load = 400 + rand() % 5000; al_late = 60 + rand() % 90; al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 300); if (!al_sent) w1++; if (al_max > m) m = al_max;
                                   me1 += al_err; if (al_blk < lo) lo = al_blk; if (al_blk > hi) hi = al_blk; }
        al_load = 0; al_late = 294; lk = lo > 139204.6 * (1 - 10e-6) && hi < 139204.6 * (1 + 10e-6);
        printf("  clock %+.1f .. %+.1f ppm off, worst %.1f us, mean %+.1f us\n", (lo / 139204.6 - 1) * 1e6, (hi / 139204.6 - 1) * 1e6, m, me1 / 40);
        ck("load comes and goes (T11: the clock learnt fell from +26 to +1 ppm, calls 0.1 ms early): clock within 10 ppm", lk, 1); ck("  in time, 40 calls", !w1 && m < 50, 1); }
      w1 = 0; m = 0; al_load = 600; al_late = 400; for (k = 0; k < 30; k++) { al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 300); if (!al_sent ) w1++; if (al_max > m) m = al_max; }
      al_load = 0; al_late = 294; printf("  %.1f us\n", m); ck("every call 0.4 ms late for a while: no block counted as lost, in time", !w1 && m < 50, 1);
      m = 0; w1 = 0; al_rxl = 1;
      for (k = 0; k < 50; k++) { al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 20); if (!al_sent) w1++; if (al_max > m) m = al_max; }
      al_rxl = 0; printf("  %.1f us\n", m); ck("calls lost while receiving: in time, 50 calls", !w1 && m < 50, 1);
      m = 0; w1 = 0;
      for (k = 0; k < 50; k++) { al_lose = 1 + k; al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 5 + rand() % 40); if (!al_sent) w1++; if (al_max > m) m = al_max; }
      al_lose = 0; printf("  %.1f us\n", m); ck("calls lost in the first 20 ms after PTT (T9: 0.29 ms late): in time, 50 calls", !w1 && m < 50, 1);
      { double w = 0, wc = 0; int den = 0, none = 0, cnt = 0; al_after = 260;      /* 130 ms: the burst it happens in, one more, then right again */
        for (k = 0; k < 400; k++) { cut_n = 1 + k % 4; cut_at = 1200 + rand() % 1500; al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 300);
            if (!al_sent) none++; if (al_deny >= 0) den++; if (sk_slip != cut_n || sk_back != cut_n || sk_pend) cnt++; if (al_end_max > w) w = al_end_max; if (al_cut_max > wc) wc = al_cut_max; }
        printf("  %.1f us at most until then, %.1f us from 130 ms after on\n", wc, w); ck("1 .. 4 blocks lost in the call, 400 calls: in time again 130 ms later", w < 60, 1); ck("  none ended", den, 0); ck("  all counted and made up for", cnt + none, 0);
        { int ns = 0, nx = 0; double se = 0, x0; sim_skc[6] = 0x48500001u; sim_skc[0] = SKC_OFF;
          for (k = 0; k < 60; k++) { cut_n = 1 + k % 4; cut_at = 1200 + rand() % 1200; al_run(1 + k % 2, (rand() % 16000) * 1000., 8, 40, 0, 0, 300);
            skip_a = 24 * cut_at - 24; skip_b = skip_a + 24 * al_after; sym_check(al_at, al_nb); ns += n_sync; if (sym_err > se) se = sym_err; nx += n_out_slot; }
          x0 = ns / 60.; printf("  %.1f bursts with a sync word each, worst symbol %.3f of 2, %d samples outside\n", x0, se, nx);
          ck("  what goes out is where it was announced, before and after", x0 > 3 && se > 0 && se < 0.35, 1); skip_a = skip_b = 0; sim_skc[6] = 0; }
        cut_n = 0; jam_n = 0; den = 0; cnt = 0; for (k = 0; k < 200; k++) { jam_n = 17 + k; cut_at = 1000 + rand() % 1000; al_run(2, 3e6, 8, 150, 0, 0, 300); cnt += sk_slip || sk_pend; den += al_deny >= 0; }
        ck("calls 1 ms late for 8 .. 108 ms, none lost: taken back", cnt + den, 0); jam_n = 0;
        { int b1 = 0, b2 = 0, b3 = 0;           /* the list status shows: every call's own, with the worst of it, from the first block on */
          for (k = 0; k < 40; k++) { uint32_t *e = sim_skl + 2; cut_at = k & 1 ? 1000 : 5 + k % 12; jam_n = 3 + k % 10; al_run(1 + k % 2, 5e6, 8, 40, 0, 0, 300);
            b1 += (sim_skl[1] & 255) != 1 || (e[0] & 0xFFFF) != (uint32_t)cut_at + 1 || (e[0] >> 16) < 990 || (e[0] >> 16) > 1100 || (e[1] & 15);
            jam_n = 0; cut_n = k & 1 ? 2 : 0; al_run(1 + k % 2, 5e6, 8, 40, 0, 0, 300); b2 += cut_n ? (sim_skl[1] & 255) != 1 || (e[1] & 15) != 2 || sim_skl[1] >> 8 != 2 : (sim_skl[1] & 255) != 0; cut_n = 0; 
            al_run(1, 5e6, 8, 40, 0, 0, 300); b3 += (sim_skl[1] & 255) != 0; }
          ck("list of late calls: once, when it began, how late at most, 40 calls", b1, 0); ck("  lost blocks in the same line, left out of pauses", b2, 0); ck("  empty again in the next call", b3, 0); }
        cut_n = 9; cut_at = 1500; al_run(2, 3e6, 8, 150, 0, 0, 300); ck("9 blocks lost at once: the call ends within 10 ms", al_deny > 1500 && al_deny < 1530, 1);
        cut_n = 2; den = 0; for (cut_at = 60; cut_at < 700; cut_at += 20) { al_run(2, 3e6, 8, 150, 0, 0, 800); den += sk_slip || al_max > 60; } ck("2 blocks lost before the call begins: not counted as its own, in time", den, 0);
        cut_n = 0; }
      al_run(2, 3e6, 8, 2200, 0, 0, 300); ck("last heard 2.2 s before: refused", al_sent == 0 && al_deny >= 0, 1); ck("  reason", sim_skc[57] & 255, 3);
      al_run(2, 3e6, 1, 150, 0, 0, 300); ck("one or two bursts: refused", al_sent == 0 && al_deny >= 0, 1); ck("  reason", sim_skc[57] & 255, 4);
      al_run(2, 3e6, 8, 150, 300, 0, 300); ck("bursts 0.6 ms apart: refused", al_sent == 0 && al_deny >= 0, 1); ck("  reason", sim_skc[57] & 255, 5);
      al_run(2, 3e6, 8, 150, 0, 0, 9999); ck("the ARM's clock never starts: refused after 1 s", al_sent == 0 && al_deny >= 1995 && al_deny <= 2005, 1); ck("  reason", sim_skc[57] & 255, 6);
      al_run(1, 3e6, 8, 150, 0, 0, 300); ck("  and the next one goes out", al_sent > 0 && al_deny < 0, 1);
      ck("the ARM is never told of a burst further off than 71 ms", sk_next() < 0 || sk_next() < 3408, 1);
    }
    sim_skc[7] = 1; mod_run(2u | 8u | 2600u << 8, -1, 12345); sim_skc[7] = 0;
    printf("  limit of 2 s: %u bursts, %u voice frames, last control byte 0x%02X, last burst announced for %.0f ms\n", dtx.n_bursts, dtx.n_vframes, dtx.ctl, n_b ? at_last / 48 : 0.);
    ck("the call ends by itself before the time limit: terminators", dtx.ctl == 0x42 && dtx.phase == DMR_TX_DONE, 1);
    ck("  after a whole superframe", dtx.n_vframes % 18, 0); ck("  the last one inside the limit", at_last / 48 < 2000 && at_last / 48 > 1400, 1);
    keyup(dmr | 1u << 31, 0); ck("ordinary DMR after all that", peak > 1000 && !sk_al, 1);
    printf("%s\n", bad ? "WRONG" : "all ok");
    return bad != 0;
}
