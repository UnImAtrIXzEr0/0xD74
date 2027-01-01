/* Test firmware for the DMR slot rhythm (src/arm/slotkey.c, make SLOTKEY=1): its clock, limits and key-down against a model of
 * the timer (one compare channel, wraps, a value already passed only fires a whole round later), the UART, the stock's
 * message queue and the stock's key-down.   ./slotkey_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#define SK_HOST
static int bad, checks;
static void ck(const char *what, long got, long want)
{
    checks++;
    printf("%-86s %ld %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %ld\n", want); bad++; }
}
static void range(const char *what, double v, double lo, double hi)
{
    checks++;
    printf("%-86s %.3f %s\n", what, v, v >= lo && v <= hi ? "ok" : "WRONG");
    if (v < lo || v > hi) { printf("   wanted %.3f .. %.3f\n", lo, hi); bad++; }
}
/* ---- the radio ---- */
static uint64_t now;                             /* ticks, 92.8 MHz */
#define PER 0x8D9A01u
static uint8_t txp[32] __attribute__((aligned(4))), dsh[32] __attribute__((aligned(4))), apc_[32], rxtx, uq_busy;
static uint32_t txcfg_[16], due, lsr = 0x60, lockbit = 1;
static int tmr_armed, locked, isr_n;
static uint64_t uart_until;                      /* our bytes are in the FIFO until then */
static uint8_t band;                             /* the sub-MPU's 'D' */
static int dac1 = -1, dac2 = -1, stock_apc, stock_kd, thr_n;
static uint8_t thr[16];
static uint8_t reply = '0'; static uint32_t ak_r4 = 0x11E96000u, r4_now = 0x11E96000u;     /* the sub-MPU's answer; the PLL's register 4 */
#define NE 4000
static struct { uint64_t t; uint32_t hz, r4; int isr; } el[NE]; static int nel, no_lock, slow;     /* frequency commands */
#define NLOG 20000
static struct { uint64_t t; uint8_t v; int isr; } lg[NLOG];
static int nlg;
static void d_set(uint8_t v, int isr) { band = v; if (nlg < NLOG) { lg[nlg].t = now; lg[nlg].v = v; lg[nlg++].isr = isr; } }
static uint32_t thr_reg_dummy;
static void thr_w(uint32_t c)
{
    thr[thr_n++] = (uint8_t)c;
    if (thr[0] == 'E') {
        if (thr_n == 11) {
            uint32_t f = 0; int i;
            for (i = 1; i < 10; i++) { if (thr[i] < '0' || thr[i] > '9') bad++; f = f * 10u + thr[i] - 48u; }
            if (thr[10] != 13 || reply != '1') { printf("bad 'E'\n"); bad++; }
            if (nel < NE) { el[nel].t = now; el[nel].hz = f; el[nel].isr = (band & 0x78u) != 0; el[nel++].r4 = r4_now; }
            thr_n = 0; uart_until = (now > uart_until ? now : uart_until) + 44330;      /* 478 us */
            lockbit = !no_lock; if (!slow) reply = '0';
        }
    } else if (thr_n == 4) {
        if (thr[0] != 'D' || thr[3] != 13) { printf("bad UART bytes\n"); bad++; }
        d_set((uint8_t)((thr[1] - 0x30) | (thr[2] - 0x30) << 4), 1);
        thr_n = 0; uart_until = now + 16120;      /* 174 us */
    }
}
static const uint8_t dtab[3][8] = { { 0x4b, 0x4b, 0x53, 0x63, 4 }, { 0x49, 0x49, 0x51, 0x61, 4 }, { 1, 2, 1, 1, 1 } };
/* what the module sees */
#define TXP txp
#define RXTX rxtx
#define DSH dsh
#define D_TAB(p, r) dtab[p][r]
#define APC apc_
#define DAC1(v) (dac1 = (int)(v))
#define DAC2(v) (dac2 = (int)(v))
#define APC_TICK() (stock_apc++)
#define KEYDOWN() (stock_kd++)
static uint8_t queue[64]; static int nq;
#define D_SEND(v) (queue[nq++] = (uint8_t)(v))   /* goes out when the stock's task runs: q_run */
static void b_send(uint32_t w) { if (w >> 26 != 4u || (w & 255u)) { printf("bad 'B'\n"); bad++; } r4_now = w; }
#define B_SEND(w) b_send(w)
#define AK_R4 ak_r4
#define PLL_REPLY reply
#define UQ_BUSY uq_busy
#define UART_THR (*(thr_arm(), &thr_reg_dummy))
static int thr_pending;
static void thr_flush(void) { if (thr_pending) { thr_pending = 0; thr_w(thr_reg_dummy); } }
static void thr_arm(void) { thr_flush(); thr_pending = 1; }
static uint32_t lsr_now(void) { return now < uart_until ? 0 : lsr; }
#define UART_LSR lsr_now()
#define PLL_LOCK lockbit
static int spin; static uint32_t tim(void) { if (spin) now += 90; return (uint32_t)(now % PER); }
#define TIM tim()
#define TMR_START(t) (due = (uint32_t)((now + (t)) % PER), tmr_armed = 1)
static int inside, stretch;                      /* ticks lost inside the interrupt, before the next value is set */
#define TMR_NEXT(t) (now += (uint64_t)inside, due = (uint32_t)(((uint64_t)due + (t) + (stretch ? (t) / 2u : 0u)) % PER), tmr_armed = 1)
#define TMR_STOP() (tmr_armed = 0)
#define TMR_DUE due
#define LOCK(f) (*(f) = 1, locked++)
#define UNLOCK(f) ((void)(f), locked--)
#define TXCFG txcfg_
static uint32_t skc_on, skc_boost, skc_live = 7, live0;
#define SKC_LIVE skc_live
#define SKC_BOOST skc_boost
/* the DAC over the SPI from the interrupt */
static int spi_stuck, rev = 3, spi_bad, spi_rx; static uint8_t dacsh[8]; static uint32_t spi_reg;
static struct { uint64_t t; int v; } dl[90000]; static int ndl;
static void spi_go(void) { int ch0 = rev >= 2; if ((spi_reg & 0xFFFFFF00u) != (0x05FD0000u | (ch0 ? 0x800u : 0x200u)) || spi_stuck) spi_bad++; dac1 = (int)(spi_reg & 255u); if (ndl < 90000) { dl[ndl].t = now; dl[ndl++].v = dac1; } }
/* two received words fit, the stock's transfers leave two behind: a third sets the overrun flag, which stays until it is written 1 */
static int spi_pend, rxn = 2, n_over; static uint32_t spi_flg = 0x200;
static uint32_t *spi_f(void) { if (spi_flg == 0x50u) spi_flg = 0x200; return &spi_flg; }
static uint32_t *spi_w(void) { spin = 1; spi_pend = 1; if (++rxn > 2) { rxn = 2; n_over++; spi_f(); spi_flg |= 0x40u; } return &spi_reg; }
static uint32_t spi_r(void) { spin = 0; if (spi_pend) { spi_pend = 0; spi_rx++; spi_go(); } if (!rxn) return 0x80000000u; rxn--; return 0; }
#define SPI_IDLE (!spi_stuck)
#define SPI_FLG (*spi_f())
#define SPI_DAT1 (*spi_w())
#define SPI_BUF spi_r()
#define BOARD_REV ((unsigned)rev)
#define DAC_SHADOW dacsh
static uint32_t skc_sym = 0xFFFFFFFFu;
#define SKC_SYM skc_sym
#define VERN(d1) ((uint8_t)(256u - (256u + (d1) - 1u) / (d1)))
static int scans, scan_req, adc_fwd, adc_bad;
#define ADC_SCAN() (scans++, scan_req = 1)
#define ADC_DONE(m) ((void)(m), adc_fwd++)
#define SKC_ON skc_on
#define DSP_MS ((uint32_t)(now / 92800u))
#include "../arm/slotkey.c"
static void q_run(void) { int i; for (i = 0; i < nq; i++) d_set(queue[i], 0); nq = 0; }
static uint32_t jit(void) { return (uint32_t)rand() % 2800u; }          /* interrupt latency, up to 30 us */
static uint32_t pub_skew;                        /* the band switch comes this much after the first step */
static int pub_n, pub_bad;                        /* switch-ons, and those whose published time (SKC_ON) was missing or wrong */
static int busy_p;                               /* per mille: the stock's queue is sending when the interrupt comes */
static void run_to(uint64_t end)                 /* the timer and its interrupt */
{
    while (tmr_armed) {
        uint64_t d = ((uint64_t)due + PER - now % PER) % PER, t = now + (d ? d : PER);
        if (t > end) break;
        now = t + jit();
        uq_busy = busy_p && rand() % 1000 < busy_p;
        isr_n++;
        {
            uint32_t pub = skc_on; int was = nlg ? (lg[nlg - 1].v & D_BANDS) != 0 : 0;
            sk_isr(); thr_flush();
            if (!busy_p && !inside && !stretch && nlg > (pub_skew ? 1 : 0) && !was && (lg[nlg - 1].v & D_BANDS)) {   /* RF comes on: did the DSP know when? */
                pub_n++;
                if (pub == SKC_NONE || (now % PER + PER - pub + (sk.variant == 'R' ? sk_lead : 0) - pub_skew) % PER > (pub_skew ? 4000u : 2800u)) pub_bad++;
            }
        }
        uq_busy = 0;
    }
    if (now < end) now = end;
}
#define MS(n) ((uint64_t)(n) * 92800u)
/* one key-up as mmdvm.c and the stock run it. Returns sk_prep's answer */
static int want;                                 /* armed anew before every key-up: arming is good for one */
static int old;                                  /* leave the learnt value's age alone */
static int apc_still;
static int keyup(int other)
{
    int r;
    if (want) { sk.arm = 1; if (!old) sk_lms = DSP_MS; }
    txcfg_[15] = 0;
    r = sk_prep(other); live0 = skc_live;
    if (r == 1) txcfg_[15] = sk_mark();
    dac1 = dac2 = -1; stock_apc = stock_kd = 0; nlg = 0; rxtx = 2; txp[0x15] = 8;
    if (r == 2) return r;
    now += MS(110);
    if (sk_on) sk_pa(); else { dsh[0x1c] = 0x63; D_SEND(0x63); }
    q_run();
    txp[0x15] = 9; now += MS(10);
    if (sk_on) sk_apc_start(); else { apc_[0] = 90; apc_[3] = 80; apc_[2] = 255; apc_[16] = apc_still ? 0 : 82; apc_[11] = 82; }
    txp[0x15] = 10; now += MS(12);
    if (sk_on) sk_live();
    run_to(now + MS(13));
    sk_apc_tick();
    return r;
}
static void keydown(void)
{
    static const uint8_t st[3] = { 0, 1, 2 };
    int i;
    txp[0x15] = 12;
    sk_keydown();
    q_run();
    for (i = 0; i < 3; i++) {
        run_to(now + MS(6));
        if (st[i] == 0) dsh[0x1c] |= 4; else if (st[i] == 1) dsh[0x1c] &= 0xbc; else dsh[0x1c] = 4;
        D_SEND(dsh[0x1c]); q_run();
        if (i == 1) apc_[2] = apc_[3] = 0;
    }
    rxtx = 1; sk_off();
    run_to(now + MS(900));
}
static int rf(uint8_t v) { return (v & D_BANDS) != 0; }
static void dmr(void) { txcfg_[0] = TXCFG_MAGIC; txcfg_[1] = 1; txcfg_[3] = 1234567; txp[5] = 2; txp[6] = 3; *(uint32_t *)txp = *(uint32_t *)dsh = 433550000u; dsh[0x19] = 0; dsh[0x0e] = 3; }
static int last_rf_after(uint64_t t) { int i, n = 0; for (i = 0; i < nlg; i++) if (lg[i].t >= t && rf(lg[i].v)) n++; return n; }
static double worst_ms(int on, double *mean, int skip)          /* longest deviation of on -> off (or period) from its plan, us */
{
    int i, n = 0; double w = 0, s = 0, last = -1;
    for (i = skip; i + 1 < nlg; i++) {
        if (!lg[i].isr) continue;
        if (on && rf(lg[i].v) && lg[i + 1].isr && !rf(lg[i + 1].v)) {
            double d = (double)(lg[i + 1].t - lg[i].t) / 92.8; s += d; n++;
            w = d - 30000 > w ? d - 30000 : 30000 - d > w ? 30000 - d : w;
        }
        if (!on && rf(lg[i].v) && !(i && rf(lg[i - 1].v))) {
            if (last >= 0) { double d = (double)lg[i].t / 92.8 - last; s += d; n++; w = d - 60000 > w ? d - 60000 : 60000 - d > w ? 60000 - d : w; }
            last = (double)lg[i].t / 92.8;
        }
    }
    *mean = n ? s / n : 0;
    return w;
}
static long rf_longest_us(void)
{
    int i; uint64_t on = 0, w = 0;
    for (i = 0; i < nlg; i++) {
        if (rf(lg[i].v)) { if (!on) on = lg[i].t; }
        else if (on) { if (lg[i].t - on > w) w = lg[i].t - on; on = 0; }
    }
    return (long)((double)w / 92.8);
}
/* the converter every 5 ms, its answer up to 1 ms later, the power as a model of both DACs, the DSP's time every 0.5 ms */
static double gain = 1, dsp_t0; static int dsp_on, dsp_step, scan_bad, d2_bad, late_done;
static double eff(void) { return dac1 * (dac2 + 1) / 256.0; }
static double worst_sym, worst_first; static int n_sym, rf_wo;
static void live(uint64_t end)
{
    uint64_t scan = now + 9280 + (uint64_t)rand() % MS(5), done = 0, dsp = now, take = 0; uint16_t msg[24]; int v = 0, i, l0 = nlg, d2 = dac2, n0 = ndl;
    memset(msg, 0, sizeof msg);
    worst_sym = worst_first = 0; n_sym = rf_wo = 0;
    while (now < end) {
        uint64_t t = end; if (scan < t) t = scan; if (done && done < t) t = done; if (dsp < t) t = dsp; if (take && take < t) t = take;
        run_to(t);
        if (now >= dsp) {                        /* the next burst that is still ahead: published at the block's end */
            dsp += 46400;
            if (dsp_on) {
                double n = floor(((double)now - dsp_t0) / MS(60)) + 1; if (n < 0) n = 0;
                skc_sym = (uint32_t)((uint64_t)(dsp_t0 + n * MS(60)) % PER);
            } else skc_sym = 0xFFFFFFFFu;
        }
        if (take && now >= take) { v = rf(band) ? (int)(gain * eff() * 16) : 0; take = 0; }
        if (done && now >= done) {
            for (i = 0; i < 16; i++) msg[8 + i] = (uint16_t)(i << 12 | (i == 11 ? v : 4095));
            msg[6] = 16; msg[7] = (*spi_f() & 0x50u) ? 0x7F00u : 0; rxn = 2; if (msg[7]) adc_bad++;
            done = 0; sk_scan_done((uint8_t *)msg);
            if (dac2 != d2) { d2 = dac2; if (rf(band)) d2_bad++; }
        }
        if (now >= scan) {
            scan += MS(5); scan_req = 0; sk_scan();
            if (scan_req) {                      /* the bus is taken for 0.3 ms: no DAC value may be due then */
                take = now + 9280 * 2; done = now + 27840 + (uint64_t)rand() % (late_done ? 900000u : 60000u);
                run_to(now + 27840); if (ndl > n0 && dl[ndl - 1].t + 27840 > now) scan_bad++;
            }
        }
        n0 = ndl;
    }
    for (i = l0; i < nlg; i++) {                 /* RF start (the first DAC value after "on") against the DSP's time */
        int a; double e;
        if (!i || rf(lg[i - 1].v) || !rf(lg[i].v)) continue;
        for (a = 0; a < ndl && (dl[a].t < lg[i].t || dl[a].v != 255); a++) ;
        if (a == ndl) break;
        e = fmod((double)dl[a].t + sk.sym_us * 92.8 - sk.lat_us * 92.8 - dsp_t0 + 1000. * MS(60), MS(60)); if (e > MS(30)) e -= MS(60);
        e = fabs(e) / 92.8; if (e > worst_sym) worst_sym = e; n_sym++;
    }
}
int main(void)
{
    double m, w; uint64_t t; int i, v, k;
    srand(7);
    ck("size of the block tools/slotkey.py reads", sizeof sk, 252);
    now = MS(5000); dmr();
    puts("-- not armed: the stock way, and the power value is learnt");
    ck("DMR, not armed: stock way", keyup(0), 0);
    ck("  the APC loop starts", stock_apc, 1);
    run_to(now + MS(300)); keydown();
    ck("  after 0.3 s nothing is learnt", sk.l_ok, 0);
    apc_still = 1; keyup(0); run_to(now + MS(2000)); keydown(); apc_still = 0;
    ck("  nor after 2 s without a single measurement (the loop stood still)", sk.l_ok, 0);
    keyup(0); run_to(now + MS(2000)); keydown();
    ck("  after 2 s it is", sk.l_ok, 1);
    ck("  first DAC", sk.l_d1, 80); ck("  second DAC", sk.l_d2, 255);
    ck("  the clock never ran", isr_n, 0);
    ck("  the stock's key-down ran once", stock_kd, 1);

    ck("one ms is what the stock counts as one (0x16A80, nine times in its code; measured on the radio)", TICKS_MS, 0x16A80);
    puts("-- armed, variant B");
    want = 1; sk.max_s = 8;
    ck("DMR key-up is taken", keyup(0), 1);
    ck("  fixed DAC value", dac1, 80); ck("  APC loop does not start", stock_apc, 0);
    ck("  up to here no RF", last_rf_after(0), 0);
    ck("  and arming is used up", sk.arm, 0);
    t = lg[0].t; run_to(now + MS(3000));
    for (i = 0; i < nlg && !rf(lg[i].v); i++) ;
    range("  first burst after PA on, ms", (double)(lg[i].t - t) / 92800, 60, 64);
    w = worst_ms(1, &m, 0); range("  burst length, mean us", m, 29990, 30010); range("  worst deviation, us (30 us interrupt delay assumed)", w, 0, 31);
    w = worst_ms(0, &m, 0); range("  period, mean us", m, 59995, 60005);
    v = 0; for (i = 1; i < nlg; i++) if (!rf(lg[i].v)) v |= lg[i].v; ck("  gap value: band switch and driver supply off", v, 0x03);
    keydown();
    ck("  ended by key-down", sk.end, SKE_KEYDOWN); ck("  receive value restored", band, 4);
    range("  measured by the firmware itself: longest interrupt delay, us", sk.lat_max / 92.8, 1, 31);

    ck("every switch-on was announced to the DSP at its time", pub_n > 40 && !pub_bad, 1);
    ck("  and nothing is announced after the end", skc_on == SKC_NONE, 1);

    puts("-- key-down at any moment: nothing after it switches on");
    for (v = 'A', k = 0; v <= 'E'; v++) for (i = 0; i < 4000; i++) {
        uint64_t kd;
        sk.variant = (uint8_t)v; busy_p = i & 1 ? 300 : 0;
        if (keyup(0) != 1) { k = 1000000; break; }
        run_to(now + (uint64_t)(rand() % 200000) * 93u);
        kd = now + 1; now++; keydown();
        k += last_rf_after(kd) + (band != 4) + (tmr_armed != 0) + (sk.run != 0);
    }
    ck("20000 key-downs in variants A to E, half with the UART in use: RF or clock afterwards", k, 0);
    busy_p = 0;

    puts("-- limits");
    for (v = 'A'; v <= 'E'; v++) {
        char s[96];
        sk.variant = (uint8_t)v; keyup(0); t = now; run_to(now + MS(30000));
        for (i = nlg - 1; i > 0 && !rf(lg[i].v) && !(lg[i].v & D_VTX1); i--) ;
        snprintf(s, sizeof s, "PTT held for 30 s, variant %c: last RF or driver value switched off after, s", v);
        range(s, (double)(lg[i + 1].t - t) / 92.8e6, 7.9, 8.1);
        ck("  reported as the time limit", sk.end, SKE_LIMIT); ck("  timer released", tmr_armed, 0); ck("  the DSP is asked to end the key-up", txcfg_[15] & 4u, 4);
        keydown(); ck("  and still off after key-down", band, 4);
    }
    sk.variant = 'B';
    txp[6] = 0; ck("power H refused", keyup(0), 2); ck("  reason", sk.end, SKE_POWER);
    txp[6] = 1; ck("power M refused", keyup(0), 2);
    txp[6] = 2; ck("power L without a value of its own refused", keyup(0), 2); ck("  reason", sk.end, SKE_NOVALUE);
    txp[6] = 3; *(uint32_t *)txp = 433562500u; ck("another frequency refused", keyup(0), 2); dmr();
    sk.max_s = 9; ck("limit above 8 s refused", keyup(0), 2); ck("  reason", sk.end, SKE_CFG); sk.max_s = 8;
    txcfg_[3] = 0; ck("no DMR ID: refused", keyup(0), 2); ck("  reason", sk.end, SKE_NOID); dmr();
    sk.arm = 1; sk.end = SKE_NONE; ck("timeslot busy before the test: not ours to answer", keyup(1), 0); ck("  reason", sk.end, SKE_OTHER); ck("  still armed", sk.arm, 1); dmr();
    sk.l_d1 = 136; ck("learnt value more than 1.5 times the start value (90) refused", keyup(0), 2); ck("  reason", sk.end, SKE_HIGH); sk.l_d1 = 80;
    want = 0; sk.arm = 0; txcfg_[3] = 0; sk.l_ok = 0; keyup(0); run_to(now + MS(2000)); keydown(); ck("a key-up without DMR ID (D-STAR) teaches nothing", sk.l_ok, 0); dmr(); sk.l_ok = 1; want = 1;
    keydown(); old = 1; now += MS(700000); ck("learnt value older than 10 minutes refused", keyup(0), 2); ck("  reason", sk.end, SKE_OLD);
    want = 0; keyup(0); run_to(now + MS(2000)); keydown(); want = 1; ck("  learnt again: taken", keyup(0), 1); keydown(); old = 0;
    sk.variant = 'F'; ck("unknown variant refused", keyup(0), 2); sk.variant = 'B';
    sk.on_us = 65000; ck("burst length out of range refused", keyup(0), 2); sk.on_us = 30000;
    dsh[0x19] = 2; ck("unknown stock table row: taken", keyup(0), 1); run_to(now + MS(500)); ck("  but never RF", last_rf_after(0), 0); keydown(); dsh[0x19] = 0;
    ck("  reason", sk.end, SKE_TABLE);

    puts("-- everything else takes the stock way while armed");
    for (i = 0; i < 6; i++) { char s[64]; if (i == 1) continue; txcfg_[1] = (uint32_t)i; snprintf(s, sizeof s, "DV key-up, target kind %d", i); ck(s, keyup(0), 0); ck("  APC loop starts", stock_apc, 1); keydown(); }
    dmr(); txp[5] = 0; ck("FM key-up on a DMR channel's band", keyup(0), 0); keydown(); txp[5] = 1; ck("NFM key-up", keyup(0), 0); keydown(); dmr();
    txcfg_[0] = 0; ck("no target known", keyup(0), 0); keydown(); dmr();
    ck("hotspot call, data job, terminal mode or refused by the polite check", keyup(1), 0); keydown();
    v = sk.l_d1; txcfg_[1] = 2; keyup(0); apc_[3] = 200; run_to(now + MS(2000)); keydown(); ck("  and none of them changes the learnt value", sk.l_d1, v); dmr();

    puts("-- faults");
    keyup(0); run_to(now + MS(400)); while (!rf(band)) run_to(now + MS(1)); txp[0x15] = 13; run_to(now + MS(61));
    ck("TX state leaves 'live' without the usual key-down: off within one period", rf(band), 0); ck("  reason", sk.end, SKE_STATE); keydown();
    keyup(0); run_to(now + MS(400)); while (!rf(band)) run_to(now + MS(1)); busy_p = 1000; run_to(now + MS(300)); busy_p = 0; run_to(now + MS(3));
    ck("UART stuck for 0.3 s: afterwards off and ended", rf(band), 0); ck("  reason", sk.end, SKE_UART); ck("  stopped", sk.run, 0); keydown();
    busy_p = 200; keyup(0); run_to(now + MS(9000)); w = worst_ms(0, &m, 0); keydown(); busy_p = 0;
    range("every fifth edge meets a message of the stock: mean period stays, us", m, 59990, 60010); range("  edges that had to wait", sk.n_defer, 20, 200);
    printf("  (worst period deviation then: %.0f us)\n", w);
    keyup(0); run_to(now + MS(400)); while (!rf(band)) run_to(now + MS(1)); busy_p = 1000; run_to(now + MS(140));
    ck("UART stuck for good, RF on: the DSP is asked to end it within 0.14 s", txcfg_[15] & 4u, 4);
    sk_kill(); ck("  its first request sets both DACs to 0, without the UART", dac1 | dac2, 0); ck("  clock stopped", sk.run | tmr_armed, 0);
    nq = 0; sk_kill(); ck("  further requests add nothing to the stock's queue", nq, 0); busy_p = 0; keydown(); ck("  reason", sk.end, SKE_UART);
    keyup(0); run_to(now + MS(400)); while (!rf(band)) run_to(now + MS(1)); tmr_armed = 0; sk_kill(); q_run();
    ck("timer dead while RF is on, the DSP's own limit asks for the end: off", rf(band), 0); ck("  DACs 0", dac1 | dac2, 0); ck("  reason", sk.end, SKE_DSP);
    run_to(now + MS(1000)); ck("  nothing comes back", last_rf_after(now - MS(1000)), 0); keydown();
    sk.arm = 1; sk_prep(0); sk_kill(); nlg = 0; txp[0x15] = 8; sk_pa(); q_run(); txp[0x15] = 9; dac1 = dac2 = -1; sk_apc_start(); txp[0x15] = 10; sk_live(); run_to(now + MS(1000));
    ck("the end asked for before 'live': no RF, no power, no clock", last_rf_after(0) + (dac1 != -1) + sk.run, 0); keydown();
    inside = 8000; keyup(0); t = now; run_to(now + MS(3000)); ck("86 us lost inside every interrupt with a step due sooner: RF never longer than 31 ms", rf_longest_us() < 31000, 1);
    sk.variant = 'D'; sk.stag_us = 100; keydown(); keyup(0); run_to(now + MS(3000)); ck("  variant D, driver 100 us apart (a command alone takes 174 us, so edges wait): never longer than 32 ms", rf_longest_us() < 32000, 1);
    inside = 9600; keydown(); keyup(0); run_to(now + MS(3000)); ck("  103 us lost: passed values are set again", sk.n_slip > 0, 1); ck("  and RF never longer than 32 ms", rf_longest_us() < 32000, 1); keydown(); inside = 0; sk.stag_us = 1000; 
    sk.variant = 'B'; keyup(0); stretch = 1; run_to(now + MS(20000)); stretch = 0; range("every step 1.5 times too long: ended by the DSP's clock after, s", sk.live_ms / 1000., 8.1, 8.4); ck("  off", rf(band), 0); keydown();
    sk.variant = 'D'; keyup(0); run_to(now + MS(1000));
    for (i = 1; i + 4 < nlg && lg[i].v != 0x23; i++) ;
    ck("variant D: band switch first", lg[i].v, 0x23); ck("  then the driver", lg[i + 1].v, 0x63); ck("  driver off", lg[i + 2].v, 0x23); ck("  band switch off", lg[i + 3].v, 0x03);
    range("  driver later by, us", (double)(lg[i + 1].t - lg[i].t) / 92.8, 960, 1040); keydown();
    puts("-- variant R: soft edges");
    {
        static const struct { uint8_t b, d; uint16_t us; } T[] = { { 3, 0, 1000 }, { 11, 255, 500 }, { 11, 80, 29500 }, { 15, 36, 1500 }, { 8, 36, 27500 } };
        for (i = 0; i < 5; i++) { sk.st[i].bits = T[i].b; sk.st[i].dac = T[i].d; sk.st[i].us = T[i].us; }
        sk.n_step = 5; sk.rf_step = 1;
    }
    sk.variant = 'R'; pub_n = pub_bad = 0; ndl = 0;
    ck("taken", keyup(0), 1);
    {
        int n1 = 0, wrong = 0; double wb = 0, wh = 0; uint64_t ton = 0, tb = 0, th = 0;
        ck("  DAC before the clock runs", dac1, 36);
        run_to(now + MS(3000));
        for (i = 1; i + 2 < nlg; i++) {                     /* every burst: on, boost, hold, soft off, off */
            int a, j;
            if (lg[i].v != 0x63) continue;
            ton = lg[i].t; n1++;
            for (a = 0; a < ndl && dl[a].t < ton; a++) ;
            if (a + 2 >= ndl) break;
            tb = dl[a].t; th = dl[a + 1].t;
            if (dl[a].v != 255 || dl[a + 1].v != 80 || dl[a + 2].v != 36) wrong++;
            if (lg[i + 1].v != 0x67 || lg[i + 2].v != 0x03) wrong++;
            for (j = 0; j < 1; j++) { double d = (double)(th - tb) / 92.8 - 500; if (d < 0) d = -d; if (d > wb) wb = d; }
            { double d = (double)(lg[i + 1].t - tb) / 92.8 - 30000; if (d < 0) d = -d; if (d > wh) wh = d; }
            { double d = (double)(tb - ton) / 92.8; if (d < 940 || d > 1060) wrong++; d = (double)(lg[i + 2].t - lg[i + 1].t) / 92.8; if (d < 1440 || d > 1560) wrong++; }
        }
        ck("  bursts seen", n1 > 45, 1); ck("  on, boost, value, soft off, off: every burst in this order and at its time", wrong, 0);
        range("  boost length off by at most, us", wb, 0, 45); range("  RF start to soft off, off by at most, us", wh, 0, 45);
        ck("  the DSP is told the start of the ramp, not of the band switch", pub_n > 40 && !pub_bad, 1);
        ck("  every DAC word is well formed and sent on an idle bus", spi_bad, 0);
    }
    keydown(); ck("  key-down: DAC 0, marker gone", dac1 | (int)skc_boost, 0);
    for (k = 0, i = 0; i < 6000; i++) {
        uint64_t kd;
        busy_p = i & 1 ? 300 : 0; keyup(0); run_to(now + (uint64_t)(rand() % 200000) * 93u);
        kd = now + 1; now++; keydown();
        k += last_rf_after(kd) + (band != 4) + (tmr_armed != 0) + (sk.run != 0) + (dac1 != 0) + (skc_boost != 0);
    }
    busy_p = 0; ck("6000 key-downs at any moment: RF, clock, DAC or marker afterwards", k, 0);
    keyup(0); run_to(now + MS(400)); while (!skc_boost) run_to(now + MS(1) / 20); spi_stuck = 1; t = now; run_to(now + MS(20));
    for (i = nlg - 1; i > 0 && rf(lg[i - 1].v) == 0; i--) ;
    ck("SPI blocked during the boost: off", rf(band), 0); range("  after, ms", (double)(lg[i].t - t) / 92800., 0, 2.8); ck("  reason", sk.end, SKE_SPI); ck("  the DSP is asked to end it", txcfg_[15] & 4u, 4);
    spi_stuck = 0; keydown(); ck("  key-down: DAC 0", dac1, 0);
    keyup(0); run_to(now + MS(400)); while (!skc_boost) run_to(now + MS(1) / 20); tmr_armed = 0; run_to(now + MS(5));
    ck("timer dead during the boost: the marker stands for the DSP", skc_boost, 1); sk_kill(); q_run(); ck("  its request: off", rf(band), 0); ck("  DACs 0, marker gone", dac1 | dac2 | (int)skc_boost, 0); keydown();
    sk.st[1].us = 2100; ck("above the learnt value for more than 2 ms: refused", keyup(0), 2); ck("  reason", sk.end, SKE_STEPS); sk.st[1].us = 500;
    sk.st[2].bits = 3; ck("no step that ends the boost: refused", keyup(0), 2); sk.st[2].bits = 11;
    sk.st[4].dac = 81; ck("resting above the learnt value: refused", keyup(0), 2); sk.st[4].dac = 36;
    sk.st[4].bits = 9; ck("last step not off: refused", keyup(0), 2); sk.st[4].bits = 0; ck("last step without a DAC value: refused", keyup(0), 2); sk.st[4].bits = 8;
    sk.st[0].us = 99; ck("step under 100 us: refused", keyup(0), 2); sk.st[0].us = 1000;
    sk.n_step = 17; ck("17 steps: refused", keyup(0), 2); sk.n_step = 0; ck("no steps (as after power-on): refused", keyup(0), 2); sk.n_step = 5;
    sk.rf_step = 5; ck("RF step outside: refused", keyup(0), 2); sk.rf_step = 1;
    keyup(0); run_to(now + MS(30000)); ck("PTT held for 30 s: the time limit", sk.end, SKE_LIMIT); ck("  RF off, DAC 0", rf(band) | dac1, 0); keydown();
    rev = 1; spi_bad = 0; keyup(0); run_to(now + MS(300)); keydown(); ck("older board: the other DAC channel", spi_bad, 0); rev = 3;
    {   /* what the tool makes with --split 300 and three values up, --down 300 */
        static const struct { uint8_t b, d; uint16_t us; } T[] = { { 2, 0, 300 }, { 3, 0, 700 }, { 11, 255, 600 }, { 11, 160, 300 }, { 11, 104, 300 }, { 11, 80, 28500 },
            { 11, 0, 300 }, { 7, 0, 1200 }, { 6, 0, 300 }, { 8, 36, 27500 } };
        static const int V[] = { 0x43, 0x63, 0x67, 0x47, 0x03 }, D[] = { 255, 160, 104, 80, 0, 36 };
        int e = 0, m, j; double w = 0;
        for (i = 0; i < 10; i++) { sk.st[i].bits = T[i].b; sk.st[i].dac = T[i].d; sk.st[i].us = T[i].us; }
        sk.n_step = 10; sk.rf_step = 2; pub_n = pub_bad = 0; keyup(0); ndl = 0; i = nlg; run_to(now + MS(6000));
        for (m = 0; i + m < nlg; m++) if (lg[i + m].v != V[m % 5]) e++;
        for (j = 0; j < ndl; j++) if (dl[j].v != D[j % 6]) e++;
        for (j = 6; j < ndl; j++) { double d = (double)(dl[j].t - dl[j - 6].t) / 92.8 - 60000; if (d < 0) d = -d; if (d > w) w = d; }
        ck("ten steps: band switch and driver apart, three values up: all in order", e, 0); ck("  commands seen", m > 480 && ndl > 580, 1);
        range("  period of every DAC value, worst deviation, us", w, 0, 45); keydown();
        for (k = 0, i = 0; i < 6000; i++) {
            uint64_t kd;
            busy_p = i & 1 ? 300 : 0; keyup(0); run_to(now + (uint64_t)(rand() % 200000) * 93u);
            kd = now + 1; now++; keydown(); k += last_rf_after(kd) + (band != 4) + (tmr_armed != 0) + (sk.run != 0) + (dac1 != 0) + (skc_boost != 0);
        }
        busy_p = 0; ck("  6000 key-downs at any moment: anything afterwards", k, 0);
    }
    puts("-- variant R: the value follows the power");
    {
        static const struct { uint8_t b, d; uint16_t us; } T[] = { { 10, 0, 300 }, { 11, 0, 300 }, { 43, 255, 1190 }, { 27, 80, 27980 }, { 11, 0, 300 }, { 7, 0, 1500 }, { 8, 0, 28430 } };
        double g, worst_all = 0, worst_jmp = 0; int j, few = 0, quiet = 0; char s[120];
        for (i = 0; i < 7; i++) { sk.st[i].bits = T[i].b; sk.st[i].dac = T[i].d; sk.st[i].us = T[i].us; }
        sk.n_step = 7; sk.rf_step = 2; sk.l_d0 = 90; sk.l_max = 255; sk.l_th[0] = 90; sk.l_th[1] = 85; sk.l_th[2] = 79; sk.l_th[3] = 76;
        sk.opt = 0; gain = 1.2; ck("taken without --track", keyup(0), 1); ndl = 0; live(now + MS(3000)); ck("  too much power: measured, not corrected", sk.n_adj == 0 && sk.n_read > 100 && dac2 == 255, 1); keydown();
        sk.opt = SKO_TRACK;
        for (j = 0; j < 4; j++) {
            static const double G[] = { 1.0, 1.2, 0.9, 0.5 };
            gain = g = G[j]; keyup(0); ndl = 0; d2_bad = scan_bad = 0; late_done = j == 2; live(now + MS(4000));
            snprintf(s, sizeof s, "power %.1f times as at learning: reading after 4 s", g); range(s, g * eff(), j == 3 ? 49 : 78.5, j == 3 ? 51 : 85.5);
            printf("  value %d/%d, time %+d us, %d corrections, %d scans left out\n", sk.dac >> 8, sk.dac & 255, sk.adj_us, sk.n_adj, sk.n_skip);
            { double w = 3160 * log(255. / (255 - eff())) - 3160 * log(255. / (255 - 80.)); if (w > 810) w = 810; range("  time above the value, off by, us", fabs(w - sk.adj_us), 0, 12); }
            {   /* the last burst: boost as long as it says, period kept */
                int a; double w = 0; for (a = ndl - 1; a > 8 && dl[a].v != 255; a--) ; a -= 4;
                for (; a > 8 && dl[a].v != 255; a--) ;
                w = (double)(dl[a + 1].t - dl[a].t) / 92.8 - (1190 + sk.adj_us); ck("  the flat part gets the first DAC's value", dl[a + 1].v, sk.dac >> 8);
                range("  boost as computed, off by, us", fabs(w), 0, 45);
            }
            for (i = 0, m = 0; i < ndl; i++) for (k = i + 1; k < ndl; k++) if (dl[i].v == 255 && dl[k].v == 255) { double d = fabs((double)(dl[k].t - dl[i].t) / 92.8 - 60000); if (d > m) m = d; break; }
            range("  period, worst deviation, us", m, 0, 45);
            ck("  the second DAC moves in the gap only, no scan on a DAC value", d2_bad + scan_bad, 0);
            ck("  never above 2 ms, never more than a quarter up", 1190 + sk.adj_us <= 2000 && sk.dac_hi >> 8 <= 100, 1); keydown(); late_done = 0;
        }
        sk.max_s = 1; d2_bad = scan_bad = 0; for (k = 0, i = 0, j = 0; j < 300; j++) { gain = 0.8 + rand() % 50 / 100.; keyup(0); ndl = 0; nlg = 0; live(now + MS(700)); k += sk.n_skip; i += sk.n_adj; keydown(); } sk.max_s = 8;
        ck("300 key-ups, scans at any phase: scan on a DAC value, or second DAC while on", scan_bad + d2_bad, 0); ck("  scans left out and corrections happened", k > 100 && i > 100, 1); printf("  %d and %d\n", k, i);
        ck("  no transfer of the converter met an error flag", adc_bad + n_over, 0);
        sk.hold = 8;
        for (j = 0; j < 4; j++) {
            static const double G[] = { 1.0, 1.05, 0.95, 1.2 };
            gain = G[j]; keyup(0); ndl = 0; live(now + MS(4000));
            snprintf(s, sizeof s, "--hold 8, power %.2f times: reading, target 82 +- 0.5", G[j]); range(s, G[j] * eff(), 81.4, 82.6);
            i = sk.n_adj; live(now + MS(2000)); ck("  and it stays: corrections in 2 s more", sk.n_adj - i <= 1, 1); keydown();
        }
        sk.hold = 0;
        spi_flg = 0x250; keyup(0); ndl = 0; live(now + MS(500)); ck("an error flag left by others: cleared, then measured", sk.n_read > 10 && !(*spi_f() & 0x50u), 1); keydown();
        sk.opt = 0; sk.st[3].bits = 11; sk.st[2].bits = 11; keyup(0); live(now + MS(700)); ck("without --track the measurements are shown too", sk.n_read > 10 && !sk.n_adj, 1); keydown(); sk.st[3].bits = 27; sk.st[2].bits = 43; sk.opt = 1;
        gain = 1; ck("  every scan was handed on to the stock", adc_fwd > 2000 && adc_fwd <= scans, 1);
        sk.st[3].us = 4000; ck("flat part under 5 ms: refused", keyup(0), 2); sk.st[3].us = 27980;
        sk.st[3].bits = 11; ck("auto without the flat part: refused", keyup(0), 2); sk.st[3].bits = 27; sk.st[3].dac = 79; ck("flat part with another value: refused", keyup(0), 2); sk.st[3].dac = 80;
        sk.tau_us = 400; ck("time constant out of range: refused", keyup(0), 2); ck("  reason", sk.end, SKE_OPT); sk.tau_us = 3160;
        sk.l_th[1] = 0; ck("no thresholds learnt: refused", keyup(0), 2); sk.l_th[1] = 85;
        puts("-- variant R: bursts in time with the DSP");
        sk.opt = 3; sk.lat_us = -700; pub_bad = 0; pub_skew = 27840;
        for (j = 0; j < 200; j++) {
            if (keyup(0) != 1) { ck("taken", 0, 1); break; }
            dsp_on = 1; dsp_t0 = (double)now + rand() % 11000000; ndl = 0; live(now + MS(700));
            if (worst_sym > worst_all) worst_all = worst_sym;
            if (n_sym < 8) few++;
            if (j % 2) dsp_t0 += 92.8 * (rand() % 4000 - 2000) ; else dsp_t0 += MS(17);
            nlg = 0; ndl = 0; live(now + MS(200)); nlg = 0; ndl = 0; live(now + MS(400)); if (worst_sym > worst_jmp) worst_jmp = worst_sym; if (n_sym < 5) few++;
            dsp_on = 0; live(now + MS(70)); nlg = 0; live(now + MS(300)); quiet += last_rf_after(0); keydown(); dsp_on = 0; live(now + MS(1));
        }
        range("200 key-ups at any phase: RF start against the first symbol, worst, us", worst_all, 0, 45); range("  the DSP moves its bursts: again in time, worst, us", worst_jmp, 0, 45);
        ck("  key-ups with a burst missing", few, 0); ck("  RF without a burst announced", quiet, 0); ck("  told the DSP the wrong time", pub_bad, 0);
        dsp_on = 1; dsp_t0 = (double)now + MS(400); sk.max_s = 8; keyup(0); ndl = 0; t = now;
        for (i = 0; i < 80; i++) { dsp_t0 += 92.8 * 2; live(now + MS(100)); }          /* the DSP's clock 20 ppm off */
        range("8 s with a clock 20 ppm off: worst, us", worst_sym, 0, 45); ck("  gaps set", sk.n_sync > 120, 1); keydown(); dsp_on = 0;
        for (k = 0, i = 0; i < 3000; i++) {
            uint64_t kd;
            dsp_on = 1; dsp_t0 = (double)now + rand() % 11000000; busy_p = i & 1 ? 300 : 0; keyup(0); live(now + (uint64_t)(rand() % 200000) * 93u);
            kd = now + 1; now++; keydown(); k += last_rf_after(kd) + (band != 4) + (tmr_armed != 0) + (sk.run != 0) + (dac1 != 0) + (skc_boost != 0);
        }
        busy_p = 0; dsp_on = 0; ck("3000 key-downs at any moment: anything afterwards", k, 0);
        sk.opt = SKO_MOD | SKO_ALIGN; ck("aligned to a downlink: taken", keyup(0), 1); ck("  the DSP is told (bits 1, 3, 4)", (int)(sk_mark() & 0xFF), 2 | 8 | 16); ck("  clock not running before it", (int)live0, 0);
        live(now + MS(70)); ck("  live: the DSP may begin", (int)skc_live, 1); keydown(); live(now + MS(1)); sk.opt = SKO_MOD; keyup(0); ck("  the next key-up begins at 0 again", (int)live0, 0); ck("  and is not aligned", (int)(sk_mark() & 16u), 0); live(now + MS(5)); keydown(); live(now + MS(1));
        sk.opt = SKO_ALIGN; ck("aligned without a call: refused", keyup(0), 2); ck("  reason", sk.end, SKE_OPT); sk.opt = 8; ck("unknown option: refused", keyup(0), 2); sk.opt = 3;
        sk.st[6].us -= 1000; ck("another period than 60 ms: refused", keyup(0), 2); sk.st[6].us += 1000; sk.opt = 0; pub_skew = 0;
    }
    puts("-- the PLL's fast mode over the edge");
    {
        static const struct { uint8_t b, d; uint16_t us; } T[] = { { 0, 0, 3500 }, { 2, 0, 300 }, { 3, 0, 300 }, { 11, 255, 1190 }, { 27, 80, 27980 }, { 11, 0, 300 }, { 7, 0, 900 }, { 8, 4, 25530 } };
        int early = 0, wrong = 0, n = 0; double lo = 1e9, hi = 0; uint64_t kd;
        for (i = 0; i < 8; i++) { sk.st[i].bits = T[i].b; sk.st[i].dac = T[i].d; sk.st[i].us = T[i].us; }
        sk.n_step = 8; sk.rf_step = 3; sk.opt = SKO_MOD; sk.lat_us = 830; sk.max_s = 8; sk.fast = 1680; sk.relock = SKR_ON; nel = 0;
        ck("taken", keyup(0), 1); ck("  register 4: fast mode, 1680 counts", (int)r4_now, 0x11E00000 | 1680 << 8);
        dsp_on = 1; dsp_t0 = (double)now + rand() % 11000000; ndl = 0; live(now + MS(3000));
        for (i = 1, k = 0; i < nlg; i++) if (rf(lg[i].v) && !rf(lg[i - 1].v)) {     /* each switch-on: one command before it */
            double d; for (; k + 1 < nel && el[k + 1].t < lg[i].t; k++) ;
            d = (double)(lg[i].t - el[k].t) / 92.8; if (d < lo) lo = d; if (d > hi) hi = d; n++;
        }
        for (i = 0; i < nel; i++) { early += el[i].isr; wrong += el[i].hz != 433550000u || el[i].r4 != r4_now; }
        ck("  bursts seen", n > 45, 1); range("  frequency sent before the band switch by, us, least", lo, 3755, 3845); range("    most", hi, 3755, 3845);
        ck("  one each", nel - n <= 1 && nel >= n && (int)sk.n_relock == nel, 1); ck("  never with the band switch or the driver on, always the same frequency", early + wrong, 0);
        range("  RF start against the first symbol, worst, us", worst_sym, 0, 45); ck("  lock and answer always there", (int)(sk.n_nolock + sk.n_norep), 0);
        keydown(); ck("  key-down: the stock's count is back", (int)r4_now, 0x11E96000);
        sk.relock |= SKR_ALT; nel = 0; keyup(0); live(now + MS(500)); for (i = 0, wrong = 0; i < nel; i++) wrong += el[i].hz != 433550000u + 2u * (uint32_t)(i & 1); ck("in turn 2 Hz higher", nel > 4 && !wrong, 1); keydown(); sk.relock = SKR_ON;
        slow = 1; keyup(0); live(now + MS(500)); ck("no answer before the switch-on: counted", sk.n_norep > 4, 1); keydown(); slow = 0; reply = '0';
        nlg = 0; no_lock = 1; keyup(0); t = now; live(now + MS(500)); ck("no lock at the switch-on: no RF", last_rf_after(0), 0); ck("  reason", sk.end, SKE_LOCK); ck("  the DSP is asked to end it", txcfg_[15] & 4u, 4); keydown(); ck("  the stock's count is back", (int)r4_now, 0x11E96000);
        sk.relock |= SKR_GO; keyup(0); live(now + MS(500)); ck("  told to go on: counted", sk.n_nolock > 4 && rf(band) + last_rf_after(0) > 4, 1); keydown(); no_lock = 0; lockbit = 1; sk.relock = SKR_ON;
        ak_r4 = 0; keyup(0); live(now + MS(100)); keydown(); ck("no sensible value of the stock's: the one it has in its code", (int)r4_now, 0x11E96000); ak_r4 = 0x11E96000u;
        keyup(0); live(now + MS(400)); sk_kill(); ck("the DSP ends it: the stock's count is back", (int)r4_now, 0x11E96000); q_run(); keydown();
        sk.fast = 0; keyup(0); ck("no count of our own: register 4 is left alone", (int)r4_now, 0x11E96000); live(now + MS(50)); keydown(); sk.fast = 1680;
        for (k = 0, i = 0; i < 3000; i++) {
            dsp_t0 = (double)now + rand() % 11000000; busy_p = i & 1 ? 300 : 0; keyup(0); live(now + (uint64_t)(rand() % 200000) * 93u);
            kd = now + 1; now++; nel = 0; keydown(); k += last_rf_after(kd) + nel + (band != 4) + (tmr_armed != 0) + (sk.run != 0) + (dac1 != 0) + (skc_boost != 0) + (r4_now != 0x11E96000u);
        }
        busy_p = 0; dsp_on = 0; ck("3000 key-downs at any moment: anything afterwards", k, 0);
        sk.relock = SKR_ON | 1; ck("in a step with the driver on: refused", keyup(0), 2); sk.relock = SKR_ON | 3; ck("after RF begins: refused", keyup(0), 2); sk.relock = SKR_ON | 128; ck("unknown bit: refused", keyup(0), 2); sk.relock = SKR_ON;
        sk.fast = 239; ck("count too small: refused", keyup(0), 2); sk.fast = 8192; ck("too large: refused", keyup(0), 2); ck("  reason", sk.end, SKE_STEPS); sk.fast = 1680;
        *(uint32_t *)dsh = 439800000u; nlg = 0; keyup(0); run_to(now + MS(300)); ck("the stock's frequency is not this key-up's: no RF", last_rf_after(0), 0); ck("  reason", sk.end, SKE_TABLE); keydown(); *(uint32_t *)dsh = 433550000u;
        sk.relock = 0; sk.opt = 0; pub_skew = 0;
    }
    sk.variant = 'B'; ndl = 0; keyup(0); run_to(now + MS(500)); ck("variant B leaves the DAC alone", ndl, 0); keydown();
    ck("interrupt locks balanced", locked, 0);
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
