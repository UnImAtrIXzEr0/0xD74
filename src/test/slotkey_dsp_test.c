/* Test firmware for the DMR slot rhythm, DSP side (src/dsp/hook.c, SLOTKEY): a key-up the ARM marks (TXCFG word 15 = 2) is a plain
 * carrier, ends as usual, and leaves nothing behind for the next one.   ./slotkey_dsp_test */
#include "../dsp/hook.c"
#include <stdio.h>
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
int main(void)
{
    uint32_t dmr = 1u | 1u << 24 | 1u << 28 | 1u << 29 | 2u << 16;
    sim_tsc_step = 0; sim_tsc = 1000;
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
    keyup(dmr | 1u << 31, 0);
    ck("ordinary DMR after all that: modulated, never ended", peak > 1000 && !drops, 1);
    printf("%s\n", bad ? "WRONG" : "all ok");
    return bad != 0;
}
