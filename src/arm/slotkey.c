/* TEST FIRMWARE ONLY (make SLOTKEY=1): switches the transmit path on and off in the 30 ms timeslot rhythm, stage 1.
 * Never part of a release: without SLOTKEY=1 this file is not compiled and none of its hooks is installed.
 *
 * Question it answers: does the sub-MPU switch the band switch (144TS / 220TS / 430TS) fast and evenly enough for DMR slots?
 * The clock runs from the ARM alone and the carrier is unmodulated (hook.c sk_tx). It is not aligned to any repeater:
 * never on a repeater's channel.
 *
 * What the stock does: 'D' + two nibbles + CR over UART0 to the sub-MPU sets, among others, bits 3 / 4 / 5 = band 144 / 220 /
 * 430 and bit 6 = supply of the driver stage (inferred). It is sent once at key-up (c00ac9f0) and in three steps at
 * key-down. c235d350+0x1C holds the last value. The power loop (APC) then moves two DACs by the measured current.
 * What happens here for a DMR key-up while a test is armed:
 *  - "PA on" is caught (mmdvm.c term_pa_on): the TX value is worked out, but not sent. No RF yet.
 *  - APC does not start. The DACs get the values an ordinary DMR transmission on the same frequency and power had when it
 *    ended (learnt in RAM only; nothing is written to the calibration or to any other flash memory).
 *  - After sk_cfg.pre_ms the clock starts: compare channel 3 of Timer64P2 (92.8 MHz, measured on the radio: V2.15-T1 took 23.2
 *    and ran four times too fast; its stock handler is empty). Its
 *    interrupt writes the four bytes to the UART itself, so the stock's message queue adds no jitter.
 *  - Limits, each enough alone: the clock's own count of steps; the DSP's clock seen from the interrupt; the DSP itself, which
 *    needs neither this timer nor the UART and ends the key-up through the radio's normal way (sk_kill sets both DACs to 0 first).
 *    After any of them the radio goes back to receive, also while PTT or a CAT TX is still held.
 *  - "Armed" is for one key-up. The learnt value expires after 10 minutes.
 *  - Key-down, a limit, or any TX state other than "live": the clock stops, "off" is the last value sent, and the
 *    stored value is the "off" one, so the stock's key-down (which only adds and removes bits) cannot switch it on again.
 * Variant R, soft edges (the hard ones of A to D put about -15 dB into the adjacent channel, EN 300 113 7.9.4.2 allows -50): one
 * period is a table of up to 16 steps, loaded over USB, so that the shape can be tuned without flashing. Each step sets band switch,
 * driver supply, soft off, and on demand the first power DAC. What tools/slotkey.py puts in:
 *  - The gates of driver and final hang on 3.3 uF (C127). In the gap it is charged to just below their threshold.
 *  - Band switch and driver on: next to no RF yet. Then the DAC goes far above the wanted value, back in steps, and to the learnt
 *    value: the voltage climbs through the threshold in about a millisecond and arrives with a rounded end.
 *  - Off: 'D' with bit 2, which the stock's key-down sends first (inferred: the discharge switch Q8. Its edge measured -52 to -63 dB
 *    at 12.5 kHz), then band switch and driver off, DAC back to the gap value.
 *  - A DAC value above the learnt one must not last: at most 2 ms in a period. If the step that ends it cannot be written within
 *    2 ms, the test ends by switching the band off, and the DSP, which sees the marker SKC_BOOST, ends the key-up when it stands
 *    for 5 ms.
 *  - These DAC values go to the SPI from the interrupt, only while the stock's SPI task is idle.
 * Everything else (FM, D-STAR, YSF, NXDN, P25, M17, hotspot, data jobs, DMR with the test not armed) takes the stock way.
 *
 * Controlled over USB with tools/slotkey.py (needs the development CAT commands, which SLOTKEY=1 includes). */
#include <stdint.h>
#ifndef SK_HOST                                 /* src/test/slotkey_test.c brings its own */
#define TXP        ((volatile uint8_t *)0xC235D940u)   /* TX params: +0 u32 Hz, +5 class (2 DV/DR), +6 power (0 H .. 3 EL), +0x15 sub-state */
#define RXTX       (*(volatile uint8_t *)0xC235D580u)  /* 1 RX, 2 TX */
#define DSH        ((volatile uint8_t *)0xC235D350u)   /* sub-MPU shadow: +0x0E u16 range, +0x15, +0x19 power, +0x1C last 'D' value */
#define D_TAB(p, r) (*(const volatile uint8_t *)(0xC00ACB38u + (p) * 8u + (r)))   /* the stock's TX values */
#define APC        ((volatile uint8_t *)0xC235D854u)   /* +0 start value, +2 second DAC, +3 first DAC */
#define DAC1(v)    ((void (*)(uint32_t))0xC00935E9u)(v)
#define DAC2(v)    ((void (*)(uint32_t))0xC0093603u)(v)
#define STEP(s, n) ((void (*)(uint32_t, uint32_t))0xC00C58BFu)(s, n)
#define APC_TICK   ((void (*)(void))0xC0092F91u)
#define KEYDOWN    ((void (*)(void))0xC00C5837u)
#define D_SEND(v)  ((void (*)(uint32_t, uint32_t, uint32_t))0xC00AAD7Du)(0x44, v, 0xFF)   /* through the stock's queue (task) */
#define UQ_BUSY    (*(volatile uint8_t *)0xC2351C85u)  /* the stock's UART0 queue: a message is going out */
#define UART_THR   (*(volatile uint32_t *)0x01C42000u)
#define UART_LSR   (*(volatile uint32_t *)0x01C42014u) /* bit 5: transmit FIFO empty */
#define PLL_LOCK   (*(volatile uint32_t *)0x01E26020u >> 13 & 1u)     /* GP0[13] */
#define TIM        (*(volatile uint32_t *)0x01F0C010u)
#define TMR_START(t) ((void (*)(uint32_t, uint32_t))0xC008C649u)(SK_CH, t)   /* t ticks from now */
#define TMR_NEXT(t)  ((void (*)(uint32_t, uint32_t))0xC008C659u)(SK_CH, t)   /* t ticks after the last compare value */
#define TMR_STOP()   ((void (*)(uint32_t))0xC008C5B1u)(SK_CH)
#define TMR_DUE    (*(volatile uint32_t *)(0xC235BD64u + 0x44u + 4u * SK_CH))  /* the compare value that just fired */
#define LOCK(f)    ((void (*)(uint32_t *))0xC0027A11u)(f)
#define UNLOCK(f)  ((void (*)(uint32_t))0xC0027A29u)(f)
#define TXCFG      ((volatile uint32_t *)0x80001F80u)
#define DSP_MS     (*(volatile uint32_t *)0x80001EC4u)
#endif
#ifndef SK_HOST
#define SKC_ON     (*(volatile uint32_t *)0x80001C04u) /* hook.c sk_out: when the next burst is switched on, a compare value */
#define SKC_BOOST  (*(volatile uint32_t *)0x80001C0Cu) /* hook.c sk_out: not 0 = the DAC stands above the learnt value */
#define SPI_IDLE   (*(volatile uint8_t *)0xC235E315u == 1u)   /* the stock's SPI0 task: 1 idle, 2 a transfer runs */
#define SPI_FLG    (*(volatile uint32_t *)0x01C41010u) /* bit 9: transmit buffer empty */
#define SPI_DAT1   (*(volatile uint32_t *)0x01C4103Cu)
#define SPI_BUF    (*(volatile uint32_t *)0x01C41040u)
#define BOARD_REV  (*(volatile uint8_t *)0xC235DFFCu)
#define DAC_SHADOW ((volatile uint8_t *)0xC235E02Cu)   /* the stock's note of what each DAC holds */
#endif
#define SKC_NONE   0xFFFFFFFFu
#define SK_STOP()  (TXCFG[15] |= 4u)              /* hook.c sk_stop: end this key-up */
#define SK_CH      3u
#define TICKS_MS   92800u
#define TICKS_US(u) ((uint32_t)(u) * 464u / 5u)
#define TIM_PERIOD 0x8D9A01u                    /* the counter runs 0 .. 0x8D9A00: 100 ms. The longest step is 60 ms */
#define TXCFG_MAGIC 0x54524D44u
#define D_BANDS    0x38u
#define D_VTX1     0x40u
#define SK_MAGIC   0x31594B53u                  /* "SKY1" */
#define SK_MAXS    8u                           /* the DSP's limit 0.6 s later, the drop within another 0.5 s: under 10 s */
#define SK_MARGIN  1856u                        /* 20 us: the least time ahead a compare value is set */
#define SK_RETRY   4640u                        /* 50 us: again, when the UART is in use */
#define SK_LEARN_MS 1000u
#define SK_FRESH_MS 600000u
#define SK_HOLD_LATE (2u * TICKS_MS)            /* variant R: the end of the boost may be late by this, then off */
#define SK_NODAC   0x100u
#define SK_SPI_TICKS 1114u                      /* 12 us: 16 bits and the delays take at most 8 (format 1, both boards) */

#define SK_STEPS   16u
#define SKB_BAND   1u
#define SKB_DRV    2u
#define SKB_SOFT   4u                           /* 'D' bit 2 */
#define SKB_DAC    8u                           /* the DAC value counts */
#define SK_BOOST_US 2000u

/* results of a refused / ended test, sk.end */
enum { SKE_NONE, SKE_KEYDOWN, SKE_LIMIT, SKE_STATE, SKE_UART, SKE_POWER, SKE_NOVALUE, SKE_CFG, SKE_TABLE, SKE_DSP, SKE_NOID, SKE_HIGH, SKE_OLD, SKE_SPI, SKE_STEPS };

/* at a fixed address (Makefile, SLOTKEY), read and written by tools/slotkey.py: keep the layout in step with it */
struct sk_s {
    uint32_t magic;                             /* 00 */
    uint8_t  arm;                               /* 04 1 = the next DMR key-up is slot-keyed, then 0 again. 0 at power-on */
    uint8_t  variant;                           /* 05 'A' .. 'E', 'R' */
    uint8_t  max_s;                             /* 06 longest transmission, 1 .. 8 s */
    uint8_t  pre_ms;                            /* 07 off after "PA on" until the first burst (C127 charges), 20 .. 90 */
    uint16_t on_us, off_us;                     /* 08 0A 5000 .. 60000 */
    uint16_t stag_us;                           /* 0C variant D: driver supply later on / earlier off, 100 .. 2000 */
    uint8_t  run;                               /* 0E the clock runs */
    uint8_t  end;                               /* 0F why the last one ended or was refused (SKE_) */
    uint32_t l_hz;                              /* 10 learnt: frequency */
    uint8_t  l_pwr, l_d1, l_d2, l_ok;           /* 14 power, the two DACs, valid */
    uint8_t  l_d0, d_on, d_off, d_last;         /* 18 the stock's start value then; 'D' on, off, last one sent */
    uint32_t n_edge;                            /* 1C 'D' commands sent by the clock */
    uint32_t n_defer;                           /* 20 edges that found the UART in use (each 50 us late) */
    uint32_t lat_max;                           /* 24 longest interrupt delay, ticks of 1/92.8 us */
    uint32_t late_max;                          /* 28 latest edge against its plan, ticks */
    uint32_t n_unlock;                          /* 2C edges at which the PLL did not report lock */
    uint32_t n_keyed;                           /* 30 slot-keyed transmissions */
    uint32_t n_slip;                            /* 34 compare values that were set too late and set again */
    uint32_t live_ms;                           /* 38 the DSP's clock from live to the last command (50 ms steps) */
    uint8_t  n_step, rf_step, spare[2];         /* 3C variant R: steps of a period; the one at which RF begins to rise */
    struct { uint8_t bits, dac; uint16_t us; } st[SK_STEPS];   /* 40 SKB_, DAC value, length 100 .. 60000 us. The last: all off, DAC at rest */
} __attribute__((aligned(4)));
#ifndef SK_HOST
__attribute__((section(".sk"), used))
#endif
struct sk_s sk = { .magic = SK_MAGIC, .variant = 'B', .max_s = 2, .pre_ms = 40, .on_us = 30000, .off_us = 30000, .stag_us = 1000 };

uint8_t sk_on;                                  /* this key-up is a test (term_tx_prep .. tx_off) */
static uint8_t sk_dmr;                          /* an ordinary DMR key-up: learn from it */
static uint32_t sk_t0;                          /* DSP_MS when it went live */
static uint32_t sk_lms;                         /* DSP_MS when the value was learnt */
static uint8_t sk_dead;                         /* sk_kill has run: nothing starts any more in this key-up */
static struct { uint8_t val; uint16_t dac; uint32_t dur; } sk_step[SK_STEPS];    /* val 0: no 'D' command */
static uint8_t sk_up;                           /* the DAC stands above the learnt value */
static uint32_t sk_lead;                        /* ticks from the first step to the start of the RF ramp */
static uint8_t sk_n, sk_i;
static uint32_t sk_late, sk_left;               /* ticks behind plan; edges left */

static int target_dmr(void) { return TXCFG[0] == TXCFG_MAGIC && (TXCFG[1] & 0xFFu) == 1u; }

/* variant R's table: ends in rest (nothing on, DAC not above the learnt value), a period of 10 .. 120 ms, and the DAC above the
   learnt value for at most 2 ms of it */
static uint32_t sk_period;
static int steps_ok(void)
{
    uint32_t i, sum = 0, up = 0, lead = 0, n = sk.n_step, last;
    if (n < 2u || n > SK_STEPS || sk.rf_step >= n) return 0;
    last = sk.st[n - 1u].bits;
    if ((last & (SKB_BAND | SKB_DRV)) || !(last & SKB_DAC) || sk.st[n - 1u].dac > sk.l_d1) return 0;
    for (last = 0, i = 0; i < n; i++) {
        uint32_t us = sk.st[i].us;
        if (us < 100u || us > 60000u || sk.st[i].bits > 15u) return 0;
        if (sk.st[i].bits & SKB_DAC) last = sk.st[i].dac;
        if (last > sk.l_d1) up += us;
        if (i < sk.rf_step) lead += us;
        sum += us;
    }
    sk_period = sum;
    return sum >= 10000u && sum <= 120000u && up <= SK_BOOST_US && lead <= 20000u;
}

/* mmdvm.c term_tx_prep, once per key-up, before anything is switched. other: this key-up is refused, a host call, a data job
   or in terminal mode. 0 = stock way, 1 = slot-keyed, 2 = refuse it (no RF) */
int sk_prep(int other)
{
    uint8_t p = TXP[6];
    if (sk.run) { sk.run = 0; TMR_STOP(); D_SEND(sk.d_off); }     /* a key-up without a key-down before it: the stock's states rule it out */
    sk_on = 0; sk_dmr = 0; sk_dead = 0; sk_n = 0;
    SKC_ON = SKC_NONE; SKC_BOOST = 0;
    if (other || TXP[5] != 2u || !target_dmr()) return 0;
    if (!sk.arm) { sk_dmr = TXCFG[3] != 0; sk_t0 = DSP_MS; return 0; }     /* no DMR ID: it is a D-STAR key-up (hook.c) */
    sk.arm = 0;                                 /* for this key-up only */
    sk.end = SKE_NONE;
    if (!TXCFG[3]) { sk.end = SKE_NOID; return 2; }
    if (((sk.variant < 'A' || sk.variant > 'E') && sk.variant != 'R') || !sk.max_s || sk.max_s > SK_MAXS || sk.pre_ms < 20u || sk.pre_ms > 90u
        || sk.on_us < 5000u || sk.on_us > 60000u || sk.off_us < 5000u || sk.off_us > 60000u
        || sk.stag_us < 100u || sk.stag_us > 2000u) { sk.end = SKE_CFG; return 2; }
    if (p != 2u && p != 3u) { sk.end = SKE_POWER; return 2; }     /* L and EL only */
    if (!sk.l_ok || sk.l_hz != *(volatile uint32_t *)TXP || sk.l_pwr != p) { sk.end = SKE_NOVALUE; return 2; }
    if (DSP_MS - sk_lms > SK_FRESH_MS) { sk.end = SKE_OLD; return 2; }
    if ((uint32_t)sk.l_d1 * 2u > (uint32_t)sk.l_d0 * 3u) { sk.end = SKE_HIGH; return 2; }      /* the loop had to push: bad load or battery */
    if (sk.variant == 'R' && !steps_ok()) { sk.end = SKE_STEPS; return 2; }
    sk_on = 1;
    return 1;
}
/* TXCFG word 15 of that key-up: the DSP's own limit, ms from key-up (about 0.2 s before "live") */
uint32_t sk_mark(void) { return 2u | ((uint32_t)sk.max_s * 1000u + 600u) << 8; }

/* instead of the stock's "PA on": its value, not sent (c00ac9f0) */
void sk_pa(void)
{
    uint32_t p = DSH[0x19], r = *(volatile uint16_t *)(DSH + 0x0E), v;
    sk.d_on = sk.d_off = DSH[0x1C];
    sk_n = 0;
    if (p > 1u || r > 3u) { sk.end = SKE_TABLE; return; }
    v = D_TAB(p, r);
    if ((v & 0x20u) && (DSH[0x15] == 2u || DSH[0x15] == 3u)) v |= 2u;
    if (!(v & D_BANDS)) { sk.end = SKE_TABLE; return; }
    sk.d_on = (uint8_t)v;
    sk.d_off = (uint8_t)(v & ~(D_BANDS | D_VTX1));
    sk.d_last = sk.d_off;
    DSH[0x1C] = sk.d_off;                       /* what the stock's key-down starts from */
    D_SEND(sk.d_off);                           /* out of receive, as the stock does here; still no band switched on */
    {
        uint32_t on = TICKS_US(sk.on_us), off = TICKS_US(sk.off_us), st = TICKS_US(sk.stag_us);
        uint8_t gap = sk.d_off, drv = (uint8_t)(v & ~D_VTX1);
        uint32_t i;
        for (i = 0; i < SK_STEPS; i++) sk_step[i].dac = SK_NODAC;
        sk_lead = 0;
        if (sk.variant == 'A') gap = (uint8_t)(v & ~D_BANDS);
        if (sk.variant == 'C') gap = drv;
        if (sk.variant == 'E') gap = (uint8_t)v;
        if (sk.variant == 'R') {
            uint8_t was = gap;                  /* the first step comes after the last one, or after sk.d_off sent above */
            for (i = 0; i < sk.n_step; i++) {
                uint32_t b = sk.st[i].bits, d = gap;
                if (b & SKB_BAND) d |= v & D_BANDS;
                if (b & SKB_DRV) d |= v & D_VTX1;
                if (b & SKB_SOFT) d |= 4u;
                sk_step[i].val = d == was ? 0 : (uint8_t)d;
                was = (uint8_t)d;
                if (b & SKB_DAC) sk_step[i].dac = sk.st[i].dac;
                sk_step[i].dur = TICKS_US(sk.st[i].us);
                if (i < sk.rf_step) sk_lead += sk_step[i].dur;
            }
            if (was != gap && !sk_step[0].val) sk_step[0].val = gap;     /* soft off kept through the gap */
            sk_n = sk.n_step;
        } else if (sk.variant == 'D') {                /* band switch on, driver on, driver off, band switch off */
            sk_step[0].val = drv; sk_step[0].dur = st;
            sk_step[1].val = (uint8_t)v; sk_step[1].dur = on - 2u * st;
            sk_step[2].val = drv; sk_step[2].dur = st;
            sk_step[3].val = gap; sk_step[3].dur = off;
            sk_n = 4;
        } else {
            sk_step[0].val = (uint8_t)v; sk_step[0].dur = on;
            sk_step[1].val = gap; sk_step[1].dur = off;
            sk_n = 2;
        }
        sk_left = (uint32_t)sk.max_s * 1000000u / (sk.variant == 'R' ? sk_period : (uint32_t)sk.on_us + sk.off_us) * sk_n;
    }
}

/* instead of the stock's APC start (sub-state 9): fixed DAC values, no loop */
void sk_apc_start(void)
{
    if (sk_n && !sk_dead) { DAC1(sk.variant == 'R' ? sk_step[sk_n - 1u].dac : sk.l_d1); DAC2(sk.l_d2); }
}

/* sk_i == 0 is what the timer is set to: when RF of the next burst begins, for the DSP */
static uint32_t rf_due(void) { uint32_t t = TMR_DUE + sk_lead; return t >= TIM_PERIOD ? t - TIM_PERIOD : t; }

/* the transmission is "live" (sub-state 10 done): start the clock */
void sk_live(void)
{
    uint32_t f = 0;
    if (!sk_n || sk_dead) return;
    sk_i = 0; sk_late = 0; sk_up = 0;
    sk.n_edge = sk.n_defer = sk.lat_max = sk.late_max = sk.n_unlock = sk.n_slip = sk.live_ms = 0;
    sk_t0 = DSP_MS;
    sk.n_keyed++;
    LOCK(&f);
    sk.run = 1;
    TMR_START((uint32_t)sk.pre_ms * TICKS_MS);
    SKC_ON = rf_due();
    UNLOCK(f);
}

static int uart_free(void) { return !UQ_BUSY && (UART_LSR & 0x20u); }
static void uart_d(uint8_t v)                   /* interrupts of this level are off, the FIFO is empty: it takes 16 bytes */
{
    UART_THR = 'D';
    UART_THR = 0x30u + (v & 15u);
    UART_THR = 0x30u + (v >> 4);
    UART_THR = 13;
    sk.d_last = v;
}

/* The first power DAC, at once. SPI0 as the stock's driver leaves it: always enabled, format and chip select in the upper half of
   SPIDAT1 (c00e8720). The driver itself sends a word of zeros before every value; its EDMA channels then get events they do not
   expect, and so they do here. The task may start a transfer as soon as we return: ours is over by then */
static int spi_free(void) { return SPI_IDLE && (SPI_FLG & 0x200u); }
static void spi_dac1(uint8_t v)
{
    uint32_t t = TIM, d;
    SPI_DAT1 = 0x05FD0000u | (BOARD_REV >= 2u ? 0x800u : 0x200u) | v;
    do { d = TIM; d = d >= t ? d - t : d + TIM_PERIOD - t; } while (d < SK_SPI_TICKS);
    (void)SPI_BUF;                              /* what came in is nothing: no overrun left behind */
    DAC_SHADOW[BOARD_REV >= 2u ? 0 : 3] = v;
}

/* interrupt 0x4D, compare channel 3 of Timer64P2 (vector in the image: stock handler c015d717 = bx lr) */
void sk_isr(void)
{
    uint32_t lag, plan, dur, ahead;
    if (!sk.run) return;
    lag = TIM; lag = lag >= TMR_DUE ? lag - TMR_DUE : lag + TIM_PERIOD - TMR_DUE;
    if (lag > TIM_PERIOD / 2u) return;          /* fired by a value set again below: the real one is still ahead */
    if (lag > sk.lat_max) sk.lat_max = lag;
    sk.live_ms = DSP_MS - sk_t0;
    if (sk.live_ms > (uint32_t)sk.max_s * 1000u + 200u) sk_left = 0;     /* a second clock: steps that took too long */
    if (TXP[0x15] != 10u || RXTX != 2u || !sk_left) {        /* not transmitting any more, or time is up: off, and no more */
        SK_STOP();                              /* also when the UART is in use just now */
        if (uart_free()) {
            sk.run = 0;
            if (sk.end != SKE_UART && sk.end != SKE_SPI) sk.end = sk_left ? SKE_STATE : SKE_LIMIT;
            uart_d(sk.d_off);
            if (sk.variant == 'R' && spi_free()) spi_dac1(0);      /* else the stock's key-down does it, right after this */
            TMR_STOP();
            SKC_ON = SKC_NONE; SKC_BOOST = 0;
            return;
        }
        plan = TICKS_MS;
    } else if ((!sk_step[sk_i].val || uart_free()) && (sk_step[sk_i].dac == SK_NODAC || spi_free())) {
        if (sk_late > sk.late_max) sk.late_max = sk_late;
        if (!PLL_LOCK) sk.n_unlock++;
        if (sk_step[sk_i].val) uart_d(sk_step[sk_i].val);
        if (sk_step[sk_i].dac != SK_NODAC) {
            sk_up = sk_step[sk_i].dac > sk.l_d1;
            if (sk_up) SKC_BOOST = 1;
            spi_dac1((uint8_t)sk_step[sk_i].dac);
            if (!sk_up) SKC_BOOST = 0;
        }
        plan = sk_step[sk_i].dur;
        if (++sk_i >= sk_n) sk_i = 0;
        sk.n_edge++; sk_left--;
        if (plan > sk_late + SK_RETRY) { plan -= sk_late; sk_late = 0; }     /* back to the plan */
        else { sk_late -= plan - SK_RETRY; plan = SK_RETRY; }
    } else {
        sk.n_defer++;
        plan = SK_RETRY; sk_late += SK_RETRY;
        if (sk_up && sk_late > SK_HOLD_LATE) { sk_left = 0; sk.end = SKE_SPI; SK_STOP(); }     /* boosted and no way to end it: off */
        else if (sk_late > 100u * TICKS_MS) { sk_left = 0; sk.end = SKE_UART; SK_STOP(); }     /* no way through: the DSP ends it, DACs first */
    }
    dur = plan < lag + SK_MARGIN ? lag + SK_MARGIN : plan;     /* never a compare value already passed: it would fire 100 ms later */
    sk_late += dur - plan;
    TMR_NEXT(dur);
    ahead = TIM; ahead = TMR_DUE >= ahead ? TMR_DUE - ahead : TMR_DUE + TIM_PERIOD - ahead;
    if (!ahead || ahead > TIM_PERIOD / 4u * 3u) {   /* the longest step is 60 ms: passed while it was being set: would fire a whole round (100 ms) later */
        sk.n_slip++; sk_late += (ahead ? TIM_PERIOD - ahead : 0u) + SK_MARGIN;
        TMR_START(SK_MARGIN);
    }
    if (!sk_i) SKC_ON = sk_left ? rf_due() : SKC_NONE;     /* the gap has begun: the DSP learns the next switch-on in time to be early */
}

/* the DSP asks for the transmission to end (walk.c, WOP_DROP, every 20 ms until it has): its limit, or SK_STOP. The DSP-control
   task, as every key-down. The DACs do not go through the UART */
void sk_kill(void)
{
    uint32_t f = 0;
    if (!sk_on || sk_dead) return;
    sk_dead = 1;
    LOCK(&f);
    if (sk.run) { sk.run = 0; TMR_STOP(); SKC_ON = SKC_NONE; SKC_BOOST = 0; if (sk.end == SKE_NONE) sk.end = SKE_DSP; }
    UNLOCK(f);
    if (sk_n) {
        DAC1(0); DAC2(0);
        DSH[0x1C] = sk.d_off; D_SEND(sk.d_off); sk.d_last = sk.d_off;
    }
}

/* instead of the stock's start of the APC loop in TX state 10 */
void sk_apc_tick(void)
{
    if (sk_on) return;
    if (sk_dmr) sk_t0 = DSP_MS;                 /* once per key-up: the loop's own timer takes over from here */
    APC_TICK();
}

/* bl c00c5836 @ c00c57ee, the first thing every key-down does, before APC stops: the clock must be dead and "off" the last
   command before the stock sends its own */
void sk_keydown(void)
{
    if (sk_on) {
        uint32_t f = 0;
        LOCK(&f);
        if (sk.run) { sk.run = 0; sk.end = SKE_KEYDOWN; TMR_STOP(); SKC_ON = SKC_NONE; SKC_BOOST = 0; }
        UNLOCK(f);
        if (sk_n) { if (sk.variant == 'R') DAC1(0); DSH[0x1C] = sk.d_off; D_SEND(sk.d_off); sk.d_last = sk.d_off; }   /* behind whatever the interrupt still wrote */
    } else if (sk_dmr) {
        uint8_t p = TXP[6], d1 = APC[3];
        if (DSP_MS - sk_t0 >= SK_LEARN_MS && (p == 2u || p == 3u) && d1) {
            sk.l_ok = 0;
            sk.l_hz = *(volatile uint32_t *)TXP; sk.l_pwr = p; sk.l_d1 = d1; sk.l_d2 = APC[2]; sk.l_d0 = APC[0];
            sk_lms = DSP_MS;
            sk.l_ok = 1;
        }
    }
    sk_dmr = 0;
    KEYDOWN();
}

/* trim.c tx_off: back in receive */
void sk_off(void) { sk_on = 0; sk_dmr = 0; sk_n = 0; }
