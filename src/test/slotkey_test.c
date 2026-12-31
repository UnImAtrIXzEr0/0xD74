/* Test firmware for the DMR slot rhythm (src/arm/slotkey.c, make SLOTKEY=1): its clock, limits and key-down against a model of
 * the timer (one compare channel, wraps, a value already passed only fires a whole round later), the UART, the stock's
 * message queue and the stock's key-down.   ./slotkey_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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
static uint8_t thr[8];
#define NLOG 20000
static struct { uint64_t t; uint8_t v; int isr; } lg[NLOG];
static int nlg;
static void d_set(uint8_t v, int isr) { band = v; if (nlg < NLOG) { lg[nlg].t = now; lg[nlg].v = v; lg[nlg++].isr = isr; } }
static uint32_t thr_reg_dummy;
static void thr_w(uint32_t c)
{
    thr[thr_n++] = (uint8_t)c;
    if (thr_n == 4) {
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
static uint32_t skc_on, skc_boost;
#define SKC_BOOST skc_boost
/* the DAC over the SPI from the interrupt */
static int spi_stuck, rev = 3, spi_bad, spi_rx; static uint8_t dacsh[8]; static uint32_t spi_reg;
static struct { uint64_t t; int v; } dl[90000]; static int ndl;
static void spi_go(void) { int ch0 = rev >= 2; if ((spi_reg & 0xFFFFFF00u) != (0x05FD0000u | (ch0 ? 0x800u : 0x200u)) || spi_stuck) spi_bad++; dac1 = (int)(spi_reg & 255u); if (ndl < 90000) { dl[ndl].t = now; dl[ndl++].v = dac1; } }
static uint32_t *spi_w(void) { spin = 1; return &spi_reg; }
static uint32_t spi_r(void) { spin = 0; spi_rx++; spi_go(); return 0; }
#define SPI_IDLE (!spi_stuck)
#define SPI_FLG 0x200u
#define SPI_DAT1 (*spi_w())
#define SPI_BUF spi_r()
#define BOARD_REV ((unsigned)rev)
#define DAC_SHADOW dacsh
#define SKC_ON skc_on
#define DSP_MS ((uint32_t)(now / 92800u))
#include "../arm/slotkey.c"
static void q_run(void) { int i; for (i = 0; i < nq; i++) d_set(queue[i], 0); nq = 0; }
static uint32_t jit(void) { return (uint32_t)rand() % 2800u; }          /* interrupt latency, up to 30 us */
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
            if (!busy_p && !inside && !stretch && nlg && !was && (lg[nlg - 1].v & D_BANDS)) {   /* RF comes on: did the DSP know when? */
                pub_n++;
                if (pub == SKC_NONE || (now % PER + PER - pub + (sk.variant == 'R' ? sk_lead : 0)) % PER > 2800u) pub_bad++;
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
static int keyup(int other)
{
    int r;
    if (want) { sk.arm = 1; if (!old) sk_lms = DSP_MS; }
    txcfg_[15] = 0;
    r = sk_prep(other);
    if (r == 1) txcfg_[15] = sk_mark();
    dac1 = dac2 = -1; stock_apc = stock_kd = 0; nlg = 0; rxtx = 2; txp[0x15] = 8;
    if (r == 2) return r;
    now += MS(110);
    if (sk_on) sk_pa(); else { dsh[0x1c] = 0x63; D_SEND(0x63); }
    q_run();
    txp[0x15] = 9; now += MS(10);
    if (sk_on) sk_apc_start(); else { apc_[0] = 90; apc_[3] = 80; apc_[2] = 255; }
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
static void dmr(void) { txcfg_[0] = TXCFG_MAGIC; txcfg_[1] = 1; txcfg_[3] = 1234567; txp[5] = 2; txp[6] = 3; *(uint32_t *)txp = 433550000u; dsh[0x19] = 0; dsh[0x0e] = 3; }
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
int main(void)
{
    double m, w; uint64_t t; int i, v, k;
    srand(7);
    ck("size of the block tools/slotkey.py reads", sizeof sk, 128);
    now = MS(5000); dmr();
    puts("-- not armed: the stock way, and the power value is learnt");
    ck("DMR, not armed: stock way", keyup(0), 0);
    ck("  the APC loop starts", stock_apc, 1);
    run_to(now + MS(300)); keydown();
    ck("  after 0.3 s nothing is learnt", sk.l_ok, 0);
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
    sk.variant = 'B'; ndl = 0; keyup(0); run_to(now + MS(500)); ck("variant B leaves the DAC alone", ndl, 0); keydown();
    ck("interrupt locks balanced", locked, 0);
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
