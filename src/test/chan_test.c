/* DMR channel change (DSP hook): what was learned from the old channel's downlink (timing, proven polarity) and from our own
 * last call there must not time a key-up on the new one. The ARM publishes both bands' receive frequency in the TX
 * config block, words 12 and 13 (src/arm/ui.c publish_chan).   ./chan_test */
#include "../dsp/hook.c"
#include <stdio.h>

uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
static int bad;
static void ck(const char *what, int got, int want)
{
    printf("%-72s %d %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %d\n", want); bad++; }
}
#define HZ_A 145000000u
#define HZ1  439562500u
#define HZ2  438225000u
/* the UI's part: target and channels published; tx_b = PTT band */
static void arm(uint32_t a, uint32_t b, int tx_b)
{
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = 1u | 2u << 16 | 1u << 24 | 1u << 28 | 1u << 29 | (uint32_t)tx_b << 30;
    sim_txcfg[12] = a; sim_txcfg[13] = b;
}
static void downlink(int b, uint32_t ago) { dl_ok[b] = 1; dl_last_ms[b] = now_ms() - ago; dl_ts2_tsc[b] = read_tsc(); rxs[b]->pol_ok = 1; }
/* a DMR key-up: 0 full wake-up, 1 in the live downlink's phase, 2 hotspot still in DMR mode, 3 our last call's phase */
static int keyup(void) { txcfg_read(); tx_slot = 2; tx_align(); return (int)(tx_al_mode & 0xFu); }
static void fresh(void)
{
    init_all();
    clk_ms = 100000;
    arm(HZ_A, HZ1, 1); rxmode_read();
}

/* a burst on band b, timeslot ts, now; the TACT that tells its slot came with it */
static void burst(int b, int ts) { dmr_rx_t *r = rxs[b]; r->t += 960000u; r->n_cach_ok++; r->cach_ts = r->t; r->cach_tc = ts == 2; r->lc_ts = r->t; }
static void lc(int b, int ts) { burst(b, ts); on_lc((void *)(intptr_t)b, 1, 0, 0, 262, 1234567); }
static void voice(int b, int ts) { burst(b, ts); on_event((void *)(intptr_t)b, DMR_EV_VOICE_BURST, rxs[b]->t, 0, 0, 0); }

int main(void)
{
    setenv("SIM_RXM", "1,1", 1);                          /* both bands on DMR channels */
    inited = 1;
    fresh(); downlink(1, 100);
    ck("same channel, downlink live: its phase", keyup(), 1);
    ck("  own call just ended there: a quick re-key keeps the phase", (dl_ok[1] = 0, keyup()), 3);

    fresh(); downlink(1, 100); arm(HZ_A, HZ2, 1);
    ck("channel changed, key-up before the receiver saw it: full wake-up", keyup(), 0);
    fresh(); downlink(1, 100); arm(HZ_A, HZ2, 1); rxmode_read();
    ck("channel changed, seen by the receiver: polarity no longer proven", rxs[1]->pol_ok, 0);
    ck("  full wake-up", keyup(), 0);
    fresh(); downlink(1, 2000); arm(HZ_A, HZ2, 1);
    ck("channel changed 2 s after the downlink: full wake-up", keyup(), 0);

    fresh(); keyup(); arm(HZ_A, HZ2, 1);
    ck("channel changed after our own call: full wake-up", keyup(), 0);
    ck("  and that call can be re-keyed", keyup(), 3);
    rxmode_read();
    ck("  also once the receiver has seen the change", keyup(), 3);

    fresh(); downlink(1, 100); arm(HZ2, HZ1, 1); rxmode_read();
    ck("the other band's channel changed: this one's downlink stays", keyup(), 1);
    ck("  and its polarity", rxs[1]->pol_ok, 1);
    fresh(); downlink(1, 100); arm(HZ_A, HZ2, 1); rxmode_read(); downlink(1, 50);
    ck("downlink heard on the new channel: its phase", keyup(), 1);
    fresh(); downlink(1, 100); rxmode_read(); rxmode_read();
    ck("no change: nothing is lost", keyup(), 1);
    /* the timeslot shown with a call (the ARM holds our texts back by it): follows the caller, but not another signal's */
    fresh(); blocks = 100000;
    lc(1, 1); ck("call on TS1: shown as TS1", ann_payload[11], 1);
    voice(1, 1); lc(0, 2); ck("  the same caller on the other band, TS2: stays", ann_payload[11], 1);
    voice(1, 1); lc(1, 2); ck("  the same caller on both slots at once: stays", ann_payload[11], 1);
    blocks += 1500; lc(1, 2); ck("  goes on on TS2 alone: follows", ann_payload[11], 2);
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
