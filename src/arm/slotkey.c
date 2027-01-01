/* TEST FIRMWARE ONLY (make SLOTKEY=1): switches the transmit path on and off in the 30 ms timeslot rhythm, stage 1.
 * Never part of a release: without SLOTKEY=1 this file is not compiled and none of its hooks is installed.
 *
 * Question it answers: does the sub-MPU switch the band switch (144TS / 220TS / 430TS) fast and evenly enough for DMR slots?
 * The clock runs from the ARM alone and the carrier is unmodulated (hook.c sk_tx), unless SKO_MOD below. It is not aligned to any repeater:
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
 * Two more parts of variant R, each switched on by itself (sk.opt):
 *  - SKO_TRACK: the learnt value follows the power. The stock's loop measures every 5 ms and corrects at once; here that would mix gap
 *    and burst and write to the DAC during an edge. So the same measurement (channel 11 of the scanning converter) counts only when
 *    it was taken in the flat part of a burst, its mean is held against the stock's own thresholds (as they stood when the value was
 *    learnt), and the correction comes in the gap, with the second DAC as the fine step, as the stock does it. The time above
 *    the value changes with it (tau_us): the voltage has to arrive at another value. A scan that would hold the SPI while a DAC value is
 *    due is left out.
 *  - SKO_MOD: the DSP sends real DMR bursts, one every 60 ms, and says when the next one begins (SKC_SYM). The gap is made so long
 *    that it fits; no burst announced: no RF.
 *  - SKO_ALIGN, with SKO_MOD: the DSP puts the call in time with the downlink it heard last, same timeslot, same time (hook.c sk_align).
 *    Without one it ends the key-up, no RF. It begins only when our clock runs (SKC_LIVE), so that no burst is lost at the start.
 * The TX frequency jumps at every switch-on (300 Hz on a cable, up to 750 Hz with an antenna: RF gets back into the oscillator, how much
 * depends on the antenna), and the PLL takes 0.8 ms to get over it. sk.relock: its own fast mode goes over the edge instead. The TX PLL is
 * part of the AK2400 (IC284, compares at 480 kHz as computed; measured with T10 the count runs as if at 240). After its frequency has been set, it runs for a count of its clock on a charge pump some
 * 50 times stronger and a second filter resistor, then goes back by itself. The stock has this switched on (register 4 = 0x1E960: 2400
 * counts, 5.0 ms), but sets the frequency once per key-up. Here the same 'E' + 9 digits goes out again in one step of the gap, every period.
 * Measured with T10: it starts, but makes it worse (1100 instead of 150 Hz after the edge, more noise beside the channel, and 1.5 ms of
 * settling when it ends). Kept for measuring only.
 * 'B' + 6 digits writes an AK2400 register: sk.fast is the count for this key-up, the stock's comes back at key-down.
 * Everything else (FM, D-STAR, YSF, NXDN, P25, M17, hotspot, data jobs, DMR with the test not armed) takes the stock way.
 *
 * Controlled over USB with tools/slotkey.py (needs the development CAT commands, which SLOTKEY=1 includes). */
#include <stdint.h>
#ifndef SK_HOST                                 /* src/test/slotkey_test.c brings its own */
#define TXP        ((volatile uint8_t *)0xC235D940u)   /* TX params: +0 u32 Hz, +5 class (2 DV/DR), +6 power (0 H .. 3 EL), +0x15 sub-state */
#define RXTX       (*(volatile uint8_t *)0xC235D580u)  /* 1 RX, 2 TX */
#define DSH        ((volatile uint8_t *)0xC235D350u)   /* sub-MPU shadow: +0x0E u16 range, +0x15, +0x19 power, +0x1C last 'D' value */
#define D_TAB(p, r) (*(const volatile uint8_t *)(0xC00ACB38u + (p) * 8u + (r)))   /* the stock's TX values */
#define APC        ((volatile uint8_t *)0xC235D854u)   /* +0 start value, +2 second DAC, +3 first DAC, +11 target, +16 last measurement */
#define DAC1(v)    ((void (*)(uint32_t))0xC00935E9u)(v)
#define DAC2(v)    ((void (*)(uint32_t))0xC0093603u)(v)
#define STEP(s, n) ((void (*)(uint32_t, uint32_t))0xC00C58BFu)(s, n)
#define APC_TICK   ((void (*)(void))0xC0092F91u)
#define KEYDOWN    ((void (*)(void))0xC00C5837u)
#define D_SEND(v)  ((void (*)(uint32_t, uint32_t, uint32_t))0xC00AAD7Du)(0x44, v, 0xFF)   /* through the stock's queue (task) */
#define B_SEND(w)  ((void (*)(uint32_t, uint32_t, uint32_t))0xC00AAE27u)(0x42, w, 0xFF)   /* same way: AK2400 register, (address << 18 | data) << 8 */
#define AK_R4      (*(volatile uint32_t *)0xC235BC10u) /* the stock's own value for register 4, as for B_SEND */
#define PLL_REPLY  (*(volatile uint8_t *)0xC235D919u)  /* the sub-MPU's answer to 'E': '0' locked. Set to '1' before asking, as the stock does */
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
#define SKC_LIVE   (*(volatile uint32_t *)0x80001C1Cu) /* hook.c: 1 = the clock runs, bursts can go out */
#define SKC_BOOST  (*(volatile uint32_t *)0x80001C0Cu) /* hook.c sk_out: not 0 = the DAC stands above the learnt value */
#define SPI_IDLE   (*(volatile uint8_t *)0xC235E315u == 1u)   /* the stock's SPI0 task: 1 idle, 2 a transfer runs */
#define SPI_FLG    (*(volatile uint32_t *)0x01C41010u) /* bit 9: transmit buffer empty */
#define SPI_DAT1   (*(volatile uint32_t *)0x01C4103Cu)
#define SPI_BUF    (*(volatile uint32_t *)0x01C41040u)
#define BOARD_REV  (*(volatile uint8_t *)0xC235DFFCu)
#define SKC_SYM    (*(volatile uint32_t *)0x80001CC8u) /* hook.c sk_out: start of the first symbol of the next burst, a timer value */
#define VERN(d1)   (((const volatile uint8_t *)0xC0093220u)[d1])     /* the stock: below this the second DAC's range belongs to d1 - 1 */
#define ADC_SCAN() ((void (*)(void))0xC0098443u)()     /* ask for the 16 channels */
#define ADC_DONE(m) ((void (*)(uint8_t *))0xC0098455u)(m)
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
#define SKB_TRACK  16u                          /* the DAC gets the tracked value, not the one in the table */
#define SKB_AUTO   32u                          /* the time above the value: gets what the tracked one adds. A SKB_TRACK step follows */
#define SKB_FLAT   64u                          /* ours: the flat part, tracked or not. Measurements count there */
#define SK_BOOST_US 2000u
#define SKO_TRACK  1u
#define SKO_MOD    2u
#define SKO_ALIGN  4u
#define SK_ADC_CH  11u
#define SK_SETTLE  (4u * TICKS_MS)              /* flat part: measured no earlier than this */
#define SK_QUIET   (3u * TICKS_MS / 4u)         /* no scan this long before a DAC value */
#define SK_SNAP    (3u * TICKS_MS)              /* the DSP moves the next burst by more: start afresh */

/* results of a refused / ended test, sk.end */
enum { SKE_NONE, SKE_KEYDOWN, SKE_LIMIT, SKE_STATE, SKE_UART, SKE_POWER, SKE_NOVALUE, SKE_CFG, SKE_TABLE, SKE_DSP, SKE_NOID, SKE_HIGH, SKE_OLD, SKE_SPI, SKE_STEPS, SKE_OPT, SKE_LOCK, SKE_OTHER };
#define SKR_ON     16u                          /* sk.relock: bits 0 .. 3 the step that sends the frequency, this bit: do it */
#define SKR_ALT    32u                          /* in turn 2 Hz higher (one step of the PLL), in case it ignores the same value */
#define SKR_GO     64u                          /* only count a switch-on without lock, do not end the test */
#define AK_FAST    0x11E00000u                  /* register 4: fast mode on, strongest pump, + count << 8 */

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
    uint8_t  n_step, rf_step, opt, relock;      /* 3C variant R (opt: SKO_): steps of a period; the one at which RF begins to rise */
    struct { uint8_t bits, dac; uint16_t us; } st[SK_STEPS];   /* 40 SKB_, DAC value, length 100 .. 60000 us. The last: all off, DAC at rest */
    uint16_t tau_us, sym_us;                    /* 80 82 SKO_TRACK: time constant of the power voltage. SKO_MOD: RF start to the first symbol */
    int16_t  lat_us;                            /* 84 SKO_MOD: from the DSP's sample to the antenna */
    uint8_t  l_max, spare2;                     /* 86 learnt: the stock's upper limit of the first DAC */
    uint8_t  l_th[4];                           /* 88 learnt: the stock's thresholds, far above, above, below, far below */
    uint16_t dac, dac_lo, dac_hi;               /* 8C 8E 90 tracked value (first DAC << 8 | second), and its range in this key-up */
    uint16_t n_read, n_adj, n_skip;             /* 92 94 96 measurements that counted, corrections, scans left out */
    int16_t  adj_us;                            /* 98 what the time above the value gets on top */
    uint16_t mean;                              /* 9A the last mean, 1/16 of a step of the stock */
    uint8_t  rd[60];                            /* 9C the last measurement of each ms after the start of RF, 0 = none */
    uint32_t n_sync, n_wait;                    /* D8 DC gaps set to the DSP's time; polls without a burst announced */
    int32_t  err, err_max;                      /* E0 E4 the last correction of a gap, the largest, ticks */
    uint8_t  hold;                              /* E8 SKO_TRACK: 0 = the stock's thresholds, else the target +- hold / 16 */
    uint8_t  l_tgt;                             /* E9 learnt: the stock's target */
    uint16_t n_spi;                             /* EA error flags of the SPI found and cleared since power-on */
    uint8_t  l_rd, spare3;                      /* EC the stock's last measurement when the value was learnt */
    uint16_t n_bad;                             /* EE scans the SPI task called bad, since power-on */
    uint16_t fast, n_norep;                     /* F0 F2 relock: count for the fast mode, 240 .. 8191 at 480 kHz, 0 = the stock's. Switch-ons before the sub-MPU's answer */
    uint32_t n_relock;                          /* F4 frequency sent again */
    uint32_t n_nolock;                          /* F8 switch-ons at which the PLL did not report lock */
} __attribute__((aligned(4)));
#ifndef SK_HOST
__attribute__((section(".sk"), used))
#endif
struct sk_s sk = { .magic = SK_MAGIC, .variant = 'B', .max_s = 2, .pre_ms = 40, .on_us = 30000, .off_us = 30000, .stag_us = 1000, .tau_us = 3160, .sym_us = 1950 };

uint8_t sk_on;                                  /* this key-up is a test (term_tx_prep .. tx_off) */
static uint8_t sk_dmr;                          /* an ordinary DMR key-up: learn from it */
static uint32_t sk_t0;                          /* DSP_MS when it went live */
static uint32_t sk_lms;                         /* DSP_MS when the value was learnt */
static uint8_t sk_dead;                         /* sk_kill has run: nothing starts any more in this key-up */
static struct { uint8_t val, flag; uint16_t dac; uint32_t dur; } sk_step[SK_STEPS];    /* val 0: no 'D' command */
static uint8_t sk_up;                           /* the DAC stands above the learnt value */
static uint32_t sk_lead;                        /* ticks from the first step to the start of the RF ramp */
static uint8_t sk_n, sk_i;
static uint32_t sk_late, sk_left;               /* ticks behind plan; edges left */

static uint8_t sk_d, sk_dmin;                   /* the first DAC's tracked value, the least it may be */
static uint8_t sk_wait;                         /* SKO_MOD: no burst announced yet, nothing is on */
static int32_t sk_adj;                          /* adj_us in ticks */
static uint32_t sk_rf0, sk_f0, sk_f1;           /* this burst: start of RF, of the flat part, its end */
static uint8_t sk_fl;                           /* bit 0 they are valid, bit 1 the correction for them is done */
static uint32_t sk_ts;                          /* when the running scan was asked for */
static uint8_t sk_ts_ok;
static uint32_t sk_sum, sk_cnt;
static uint8_t sk_e[2][11], sk_alt;             /* sk.relock: the two texts, which one is next */
static uint8_t sk_bi;                           /* the step that switches the band on */
static uint8_t sk_fset;                         /* register 4 holds our count */

/* b - a on the timer's circle, 0 .. TIM_PERIOD - 1 */
static uint32_t since(uint32_t a, uint32_t b) { return b >= a ? b - a : b + TIM_PERIOD - a; }
static int target_dmr(void) { return TXCFG[0] == TXCFG_MAGIC && (TXCFG[1] & 0xFFu) == 1u; }

/* variant R's table: ends in rest (nothing on, DAC not above the learnt value), a period of 10 .. 120 ms, and the DAC above the
   learnt value for at most 2 ms of it */
static uint32_t sk_period;
static int steps_ok(void)
{
    uint32_t i, sum = 0, up = 0, lead = 0, n = sk.n_step, last, low = 0;
    if (n < 2u || n > SK_STEPS || sk.rf_step >= n) return 0;
    last = sk.st[n - 1u].bits;
    if ((last & (SKB_BAND | SKB_DRV)) || !(last & SKB_DAC) || sk.st[n - 1u].dac > sk.l_d1) return 0;
    for (last = 0, i = 0; i < n; i++) {
        uint32_t us = sk.st[i].us;
        if (us < 100u || us > 60000u || sk.st[i].bits > 63u) return 0;
        if (sk.st[i].bits & SKB_AUTO) {         /* above the value, and the flat part follows */
            if (!(sk.st[i].bits & SKB_DAC) || (sk.st[i].bits & SKB_TRACK) || sk.st[i].dac <= sk.l_d1 || i + 2u >= n
                || !(sk.st[i + 1u].bits & SKB_TRACK) || sk.st[i + 1u].us < 5000u) return 0;
        }
        if (sk.st[i].bits & SKB_TRACK) {
            if ((sk.st[i].bits & (SKB_BAND | SKB_DRV | SKB_SOFT | SKB_DAC)) != (SKB_BAND | SKB_DRV | SKB_DAC) || sk.st[i].dac != sk.l_d1) return 0;
        } else if ((sk.st[i].bits & SKB_DAC) && sk.st[i].dac <= sk.l_d1 && sk.st[i].dac > low) low = sk.st[i].dac;
        if (sk.st[i].bits & SKB_DAC) last = sk.st[i].dac;
        if (last > sk.l_d1) up += us;
        if (i < sk.rf_step) lead += us;
        sum += us;
    }
    sk_period = sum;
    sk_dmin = (uint8_t)(low > sk.l_d1 * 3u / 4u ? low : sk.l_d1 * 3u / 4u);
    return sum >= 10000u && sum <= 120000u && up <= SK_BOOST_US && lead <= 20000u;
}

/* sk.relock: in a step with nothing on, before RF begins, and its 11 bytes (0.48 ms) out before the next command */
static int relock_ok(void)
{
    uint32_t i = sk.relock & 15u;
    if (!(sk.relock & SKR_ON)) return 1;
    return sk.variant == 'R' && sk.relock < 128u && i < sk.rf_step && !(sk.st[i].bits & (SKB_BAND | SKB_DRV)) && sk.st[i].us >= 1000u
        && (!sk.fast || (sk.fast >= 240u && sk.fast <= 8191u));
}
static void fast_back(void)
{
    if (!sk_fset) return;
    sk_fset = 0;
    B_SEND((AK_R4 & 0xFE0000FFu) == 0x10000000u && (AK_R4 & 0x1FFF00u) ? AK_R4 : AK_FAST | 2400u << 8);
}
static int relock_text(void)                    /* from the frequency the stock has sent for this key-up */
{
    uint32_t f = *(volatile uint32_t *)DSH, t = *(volatile uint32_t *)TXP, d = f > t ? f - t : t - f, i, k;
    if (d > 5000u || f < 100000000u || f > 999999000u) return 0;
    for (k = 0; k < 2u; k++) {
        t = f + 2u * k;
        sk_e[k][0] = 'E'; sk_e[k][10] = 13;
        for (i = 9; i; i--) { sk_e[k][i] = (uint8_t)(0x30u + t % 10u); t /= 10u; }
    }
    sk_alt = 0;
    return 1;
}

/* mmdvm.c term_tx_prep, once per key-up, before anything is switched. other: this key-up is refused, a host call, a data job
   or in terminal mode. 0 = stock way, 1 = slot-keyed, 2 = refuse it (no RF) */
int sk_prep(int other)
{
    uint8_t p = TXP[6];
    fast_back();
    if (sk.run) { sk.run = 0; TMR_STOP(); D_SEND(sk.d_off); }     /* a key-up without a key-down before it: the stock's states rule it out */
    sk_on = 0; sk_dmr = 0; sk_dead = 0; sk_n = 0;
    SKC_ON = SKC_NONE; SKC_BOOST = 0; SKC_LIVE = 0; sk_fl = 0; sk_ts_ok = 0; sk_wait = 0; sk_adj = 0;
    if (other && sk.arm && TXP[5] == 2u && target_dmr()) sk.end = SKE_OTHER;     /* stays armed */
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
    if ((sk.variant == 'R' && !steps_ok()) || !relock_ok()) { sk.end = SKE_STEPS; return 2; }
    if (sk.variant != 'R') sk.opt = 0;
    if (sk.opt > 7u || (sk.opt & (SKO_MOD | SKO_ALIGN)) == SKO_ALIGN || ((sk.opt & SKO_TRACK) && (sk.tau_us < 500u || sk.tau_us > 6000u || !sk.l_th[1] || sk.l_th[1] <= sk.l_th[2] || (sk.hold && !sk.l_tgt)))
        || ((sk.opt & SKO_MOD) && (sk.sym_us > 5000u || sk.lat_us < -10000 || sk.lat_us > 10000 || sk_period != 60000u))) { sk.end = SKE_OPT; return 2; }
    sk_on = 1;
    return 1;
}
/* TXCFG word 15 of that key-up: the DSP's own limit, ms from key-up (about 0.2 s before "live") */
uint32_t sk_mark(void) { return 2u | (sk.opt & SKO_MOD ? 8u : 0u) | (sk.opt & SKO_ALIGN ? 16u : 0u) | (sk.relock & SKR_ON ? 32u : 0u) | ((uint32_t)sk.max_s * 1000u + 600u) << 8; }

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
    if ((sk.relock & SKR_ON) && !relock_text()) { sk.end = SKE_TABLE; return; }
    sk.n_relock = sk.n_nolock = sk.n_norep = 0;
    sk.d_on = (uint8_t)v;
    sk.d_off = (uint8_t)(v & ~(D_BANDS | D_VTX1));
    sk.d_last = sk.d_off;
    DSH[0x1C] = sk.d_off;                       /* what the stock's key-down starts from */
    D_SEND(sk.d_off);                           /* out of receive, as the stock does here; still no band switched on */
    if ((sk.relock & SKR_ON) && sk.fast) { sk_fset = 1; B_SEND(AK_FAST | (uint32_t)sk.fast << 8); }
    {
        uint32_t on = TICKS_US(sk.on_us), off = TICKS_US(sk.off_us), st = TICKS_US(sk.stag_us);
        uint8_t gap = sk.d_off, drv = (uint8_t)(v & ~D_VTX1);
        uint32_t i;
        for (i = 0; i < SK_STEPS; i++) { sk_step[i].dac = SK_NODAC; sk_step[i].flag = 0; }
        sk_lead = 0; sk_bi = SK_STEPS;
        if (sk.variant == 'A') gap = (uint8_t)(v & ~D_BANDS);
        if (sk.variant == 'C') gap = drv;
        if (sk.variant == 'E') gap = (uint8_t)v;
        if (sk.variant == 'R') {
            uint8_t was = gap;                  /* the first step comes after the last one, or after sk.d_off sent above */
            for (i = 0; i < sk.n_step; i++) {
                uint32_t b = sk.st[i].bits, d = gap;
                if (b & SKB_BAND) { d |= v & D_BANDS; if (sk_bi == SK_STEPS) sk_bi = (uint8_t)i; }
                if (b & SKB_DRV) d |= v & D_VTX1;
                if (b & SKB_SOFT) d |= 4u;
                sk_step[i].val = d == was ? 0 : (uint8_t)d;
                was = (uint8_t)d;
                if (b & SKB_DAC) sk_step[i].dac = sk.st[i].dac;
                sk_step[i].dur = TICKS_US(sk.st[i].us);
                sk_step[i].flag = (uint8_t)(b & (SKB_TRACK | SKB_AUTO));
                if ((b & (SKB_BAND | SKB_DRV | SKB_SOFT | SKB_DAC)) == (SKB_BAND | SKB_DRV | SKB_DAC) && sk.st[i].dac == sk.l_d1 && sk.st[i].us >= 5000u)
                    sk_step[i].flag |= SKB_FLAT;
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
    sk_d = sk.l_d1; sk_adj = 0; sk_fl = 0; sk_sum = sk_cnt = 0;
    sk.dac = sk.dac_lo = sk.dac_hi = (uint16_t)(sk.l_d1 << 8 | sk.l_d2);
    sk.n_read = sk.n_adj = sk.n_skip = sk.mean = 0; sk.adj_us = 0; sk.n_sync = sk.n_wait = 0; sk.err = sk.err_max = 0;
    { uint32_t i; for (i = 0; i < sizeof sk.rd; i++) sk.rd[i] = 0; }
    sk_wait = sk.opt & SKO_MOD ? 1 : 0;
    sk.n_edge = sk.n_defer = sk.lat_max = sk.late_max = sk.n_unlock = sk.n_slip = sk.live_ms = 0;
    sk_t0 = DSP_MS;
    sk.n_keyed++;
    LOCK(&f);
    sk.run = 1;
    TMR_START((uint32_t)sk.pre_ms * TICKS_MS);
    SKC_ON = sk_wait ? SKC_NONE : rf_due();
    SKC_LIVE = 1;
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

static void uart_e(void)                        /* as uart_d. With a 'D' before it 15 bytes */
{
    uint32_t i;
    PLL_REPLY = '1';
    for (i = 0; i < 11u; i++) UART_THR = sk_e[sk_alt][i];
    if (sk.relock & SKR_ALT) sk_alt ^= 1u;
    sk.n_relock++;
}

/* The first power DAC, at once. SPI0 as the stock's driver leaves it: always enabled, format and chip select in the upper half of
   SPIDAT1 (c00e8720). The stock leaves up to two received words behind and takes them out before its next transfer. So must we:
   a third one sets the overrun flag, which the stock never clears but reads after every transfer, and then the converter's
   values (current, battery) are thrown away until power-off (V2.15-T3, T4). The driver itself sends a word of zeros before every value; its EDMA channels then get events they do not
   expect, and so they do here. The task may start a transfer as soon as we return: ours is over by then */
static void spi_heal(void)                      /* overrun and bit error: written 1 = cleared */
{
    if (SPI_FLG & 0x50u) { SPI_FLG = 0x50u; if (sk.n_spi < 65535u) sk.n_spi++; }
}
static int spi_free(void) { return SPI_IDLE && (SPI_FLG & 0x200u); }
static void spi_dac1(uint8_t v)
{
    uint32_t t, d, i;
    for (i = 0; i < 4u && !(SPI_BUF & 0x80000000u); i++) ;       /* bit 31: nothing left */
    t = TIM;
    SPI_DAT1 = 0x05FD0000u | (BOARD_REV >= 2u ? 0x800u : 0x200u) | v;
    do { d = TIM; d = d >= t ? d - t : d + TIM_PERIOD - t; } while (d < SK_SPI_TICKS);
    (void)SPI_BUF;                              /* what came in is nothing */
    spi_heal();
    DAC_SHADOW[BOARD_REV >= 2u ? 0 : 3] = v;
}

/* SKO_MOD: ticks from the compare value that just fired to the first step that puts the DSP's next burst in its place */
static uint32_t to_burst(void)
{
    uint32_t t = SKC_SYM, back = sk_lead + TICKS_US(sk.sym_us) + 10000u * TICKS_MS / 1000u - (uint32_t)((int32_t)sk.lat_us * 464 / 5);
    if (t >= TIM_PERIOD) return SKC_NONE;
    t += 10000u * TICKS_MS / 1000u; if (t >= TIM_PERIOD) t -= TIM_PERIOD;     /* 10 ms on both sides: back stays positive */
    t = since(back, t);
    return since(TMR_DUE, t);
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
    if ((sk.relock & SKR_ON) && !sk_wait && sk_i == sk_bi && sk_left && !PLL_LOCK) {
        sk.n_nolock++;
        if (!(sk.relock & SKR_GO)) { sk_left = 0; sk.end = SKE_LOCK; }     /* never RF on a frequency that is not there yet */
    }
    if (TXP[0x15] != 10u || RXTX != 2u || !sk_left) {        /* not transmitting any more, or time is up: off, and no more */
        SK_STOP();                              /* also when the UART is in use just now */
        if (uart_free()) {
            sk.run = 0;
            if (sk.end != SKE_UART && sk.end != SKE_SPI && sk.end != SKE_LOCK) sk.end = sk_left ? SKE_STATE : SKE_LIMIT;
            uart_d(sk.d_off);
            if (sk.variant == 'R' && spi_free()) spi_dac1(0);      /* else the stock's key-down does it, right after this */
            TMR_STOP();
            SKC_ON = SKC_NONE; SKC_BOOST = 0;
            return;
        }
        plan = TICKS_MS;
    } else if (sk_wait) {                       /* nothing is on. The burst's start must be ahead, with time to spare */
        plan = to_burst();
        if (plan == SKC_NONE || plan < TICKS_MS + lag || plan > 70u * TICKS_MS) { plan = TICKS_MS; sk.n_wait++; }
        else { sk_wait = 0; sk_late = 0; }
    } else if (((!sk_step[sk_i].val && sk.relock != (SKR_ON | (sk.relock & 0x60u) | sk_i)) || uart_free()) && (sk_step[sk_i].dac == SK_NODAC || spi_free())) {
        if (sk_late > sk.late_max) sk.late_max = sk_late;
        if (!PLL_LOCK) sk.n_unlock++;
        if (sk_step[sk_i].val) uart_d(sk_step[sk_i].val);
        if (sk.relock & SKR_ON) {
            if (sk_i == (sk.relock & 15u)) uart_e();
            else if (sk_i == sk_bi && PLL_REPLY != '0' && sk.n_norep < 65535u) sk.n_norep++;
        }
        if (sk_step[sk_i].dac != SK_NODAC) {
            uint8_t v = sk_step[sk_i].flag & SKB_TRACK ? sk_d : (uint8_t)sk_step[sk_i].dac;
            sk_up = v > sk_d;
            if (sk_up) SKC_BOOST = 1;
            spi_dac1(v);
            if (!sk_up) SKC_BOOST = 0;
        }
        plan = sk_step[sk_i].dur;
        if (sk_step[sk_i].flag & SKB_AUTO) plan += (uint32_t)sk_adj;
        if (sk.variant == 'R') {
            if (sk_i == sk.rf_step) { sk_rf0 = TMR_DUE; sk_fl = 0; }
            if (sk_step[sk_i].flag & SKB_FLAT) {
                if (sk_i && (sk_step[sk_i - 1u].flag & SKB_AUTO)) plan -= (uint32_t)sk_adj;
                sk_f0 = TMR_DUE; sk_f1 = TMR_DUE + plan; if (sk_f1 >= TIM_PERIOD) sk_f1 -= TIM_PERIOD;
                sk_fl = 1;
            }
        }
        if (++sk_i >= sk_n) sk_i = 0;
        sk.n_edge++; sk_left--;
        if (!sk_i && (sk.opt & SKO_MOD)) {      /* the gap: as long as it takes to meet the next burst */
            uint32_t to = to_burst();
            int32_t e = (int32_t)(to - plan + sk_late);
            if (to != SKC_NONE && to > TICKS_MS && e < (int32_t)SK_SNAP && e > -(int32_t)SK_SNAP) {
                sk.err = e; if (e < 0) e = -e;
                if (e > sk.err_max) sk.err_max = e;
                sk.n_sync++; plan = to; sk_late = 0;
            } else { sk_wait = 1; sk_late = 0; plan = TICKS_MS; }
        }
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
    if (!sk_i) SKC_ON = sk_left && !sk_wait ? rf_due() : SKC_NONE;     /* the gap has begun: the DSP learns the next switch-on in time to be early */
}

/* bl c0098442 @ c00984ee, every 5 ms, the converter's task: asks the SPI task to read all 16 channels, some 0.2 ms */
void sk_scan(void)
{
    uint32_t f = 0, i, t;
    int skip = 0;
    LOCK(&f);
    if (sk.run && sk.variant == 'R' && !sk_wait) {
        t = since(TIM, TMR_DUE);                /* to the next step */
        if (t > TIM_PERIOD / 4u * 3u) t = 0;    /* it is due, or running late */
        for (i = 0; i < sk_n && t < SK_QUIET && !skip; i++) {
            uint32_t k = sk_i + i < sk_n ? sk_i + i : sk_i + i - sk_n;
            skip = sk_step[k].dac != SK_NODAC;
            t += sk_step[k].dur;
        }
        if (skip) sk.n_skip++;
    }
    if (!skip) { sk_ts = TIM; sk_ts_ok = sk.run; }
    UNLOCK(f);
    if (!skip) ADC_SCAN();
}

/* one correction, in the gap. The thresholds are the stock's, so is the fine step: the second DAC, and the first one when that is through */
static void sk_track(void)
{
    uint32_t hi2 = sk.l_th[0] * 16u, hi = sk.l_th[1] * 16u, lo = sk.l_th[2] * 16u, lo2 = sk.l_th[3] * 16u, h = sk.hold, g = sk.l_tgt * 16u, m = sk_sum / sk_cnt, f = 0;
    uint32_t d1 = sk.dac >> 8, d2 = sk.dac & 255u, n = 0, up = 0, max;
    int32_t x, a, full;
    sk.mean = (uint16_t)m; sk_sum = sk_cnt = 0;
    if (h) { hi = g + h; hi2 = g + 4u * h; lo = g > h ? g - h : 1u; lo2 = g > 4u * h ? g - 4u * h : 1u; }
    if (m >= hi) n = m >= hi2 ? 5u : 2u;        /* below the upper threshold and not below the lower one: as the stock, leave it */
    else if (m < lo) { up = 1; n = m < lo2 ? 5u : 2u; }
    if (!n) return;
    max = sk.l_d1 * 5u / 4u;
    if (max > sk.l_d0 * 3u / 2u) max = sk.l_d0 * 3u / 2u;
    if (max > sk.l_max) max = sk.l_max;
    if (max < sk.l_d1) max = sk.l_d1;
    if (max > 254u) max = 254u;
    while (n--) {
        if (up) {
            if (d2 < 255u) d2++;
            else if (d1 < max) { d1++; d2 = VERN(d1); }
        } else {
            if (d2 > VERN(d1)) d2--;
            else if (d1 > sk_dmin) { d1--; d2 = 255u; }
        }
    }
    if ((d1 << 8 | d2) == sk.dac) return;
    /* the time from the gap's value to this one: tau * -ln(1 - x), x = the change / (top - learnt), to the second order */
    full = 255 * 256 - (int32_t)(sk.l_d1 * (sk.l_d2 + 1u));
    x = (int32_t)(d1 * (d2 + 1u)) - (int32_t)(sk.l_d1 * (sk.l_d2 + 1u));
    a = full > 0 ? (int32_t)sk.tau_us * x / full : 0;
    a += a * a / (2 * (int32_t)sk.tau_us);
    {
        uint32_t i, u = 0, o = 0;
        for (i = 0; i < sk.n_step; i++) if ((sk.st[i].bits & SKB_DAC) && sk.st[i].dac > sk.l_d1) { u += sk.st[i].us; if (sk.st[i].bits & SKB_AUTO) o = sk.st[i].us; }
        if (a > (int32_t)(SK_BOOST_US - u)) a = (int32_t)(SK_BOOST_US - u);
        if (a < -(int32_t)(o / 2u)) a = -(int32_t)(o / 2u);
    }
    LOCK(&f);
    sk_d = (uint8_t)d1; sk_adj = a * 464 / 5;
    UNLOCK(f);
    sk.dac = (uint16_t)(d1 << 8 | d2); sk.adj_us = (int16_t)a; sk.n_adj++;
    if (sk.dac < sk.dac_lo) sk.dac_lo = sk.dac;
    if (sk.dac > sk.dac_hi) sk.dac_hi = sk.dac;
    DAC2(d2);
}

/* bl c0098454 @ c004dd80: the 16 values are in, the same task. m + 0x0C: how many, + 0x0F: 0 = good, + 0x10: channel << 12 | 12 bits */
void sk_scan_done(uint8_t *m)
{
    const uint16_t *w = (const uint16_t *)(void *)(m + 0x0C);
    uint32_t i, f = 0, v = 0, t, rf0, f0, f1, fl, now, left;
    if (m[0x0F]) { uint32_t g = 0; LOCK(&g); if (sk.n_bad < 65535u) sk.n_bad++; if (SPI_IDLE) spi_heal(); UNLOCK(g); }
    if (sk_ts_ok && sk.run && w[0] == 16u && !m[0x0F]) {
        for (i = 0; i < 16u; i++) if (w[2u + i] >> 12 == SK_ADC_CH) v = w[2u + i] & 0xFFFu;
        LOCK(&f);
        t = sk_ts; rf0 = sk_rf0; f0 = sk_f0; f1 = sk_f1; fl = sk_fl; now = TIM;
        left = sk_i ? 0 : since(now, TMR_DUE);  /* what remains of the gap; past or not in it: no time */
        if (left > TIM_PERIOD / 4u * 3u || sk_wait) left = 0;
        UNLOCK(f);
        if (fl & 1u) {
            i = since(rf0, t) / TICKS_MS;
            if (i < sizeof sk.rd) sk.rd[i] = (uint8_t)(v >> 4);
            i = since(f0, t);
            if (i >= SK_SETTLE && i + TICKS_MS <= since(f0, f1)) { sk_sum += v; sk_cnt++; sk.n_read++; }
            if (sk_cnt >= 2u && !(fl & 2u) && left > 5u * TICKS_MS && (sk.opt & SKO_TRACK)) {
                LOCK(&f); sk_fl |= 2u; UNLOCK(f);          /* once per burst */
                sk_track();
            }
        }
    }
    sk_ts_ok = 0;
    ADC_DONE(m);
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
    fast_back();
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
        fast_back();
    } else if (sk_dmr) {
        uint8_t p = TXP[6], d1 = APC[3];
        if (DSP_MS - sk_t0 >= SK_LEARN_MS && (p == 2u || p == 3u) && d1 && APC[16]) {      /* without a measurement the loop stood still */
            sk.l_ok = 0;
            sk.l_hz = *(volatile uint32_t *)TXP; sk.l_pwr = p; sk.l_d1 = d1; sk.l_d2 = APC[2]; sk.l_d0 = APC[0]; sk.l_max = APC[5]; sk.l_tgt = APC[11]; sk.l_rd = APC[16];
            sk.l_th[0] = APC[9]; sk.l_th[1] = APC[10]; sk.l_th[2] = APC[12]; sk.l_th[3] = APC[13];
            sk_lms = DSP_MS;
            sk.l_ok = 1;
        }
    }
    sk_dmr = 0;
    KEYDOWN();
}

/* trim.c tx_off: back in receive */
void sk_off(void) { sk_on = 0; sk_dmr = 0; sk_n = 0; }
