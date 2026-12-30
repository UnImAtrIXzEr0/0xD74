/* Test firmware for the DMR slot rhythm, DSP side (src/dsp/hook.c, SLOTKEY): a key-up the ARM marks (TXCFG word 15 = 2) is a plain
 * carrier, ends as usual, and leaves nothing behind for the next one.   ./slotkey_dsp_test */
#include "../dsp/hook.c"
#include <stdio.h>
uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
int sim_walk_op(int op) { printf("walk op %d\n", op); return 1; }
static int bad;
static void ck(const char *what, int got, int want)
{
    printf("%-78s %d %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %d\n", want); bad++; }
}
static int peak, done_ms, walks;
static void keyup(uint32_t mode, uint32_t deny)
{
    int n, i;
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = mode; sim_txcfg[2] = 262; sim_txcfg[3] = 1234567;
    sim_txcfg[12] = sim_txcfg[13] = 433550000u; sim_txcfg[15] = deny;
    sim_release = 0; peak = 0; done_ms = 0; walks = 0;
    sim_tsc += 139204600u;
    for (n = 0; n < 8000; n++) {                 /* 4 s, released after 3 s */
        int16_t o[24];
        for (i = 0; i < 24; i++) o[i] = (int16_t)(i & 8 ? 3000 : -3000);     /* the stock's D-STAR */
        if (n == 6000) sim_release = 1;
        sim_tsc += 139204u;
        tx_common(o, 1);
        for (i = 0; i < 24; i++) { int v = o[i] < 0 ? -o[i] : o[i]; if (v > peak) peak = v; }
        if (walk_st != W_OFF) walks++;
        if (tx_rel_back && !done_ms) done_ms = n / 2 - 3000;
        if (tx_rel_back) break;
    }
}
int main(void)
{
    uint32_t dmr = 1u | 1u << 24 | 1u << 28 | 1u << 29 | 2u << 16;
    sim_tsc_step = 0; sim_tsc = 1000;
    keyup(dmr | 1u << 31, 2);
    ck("marked DMR key-up, simplex channel: highest sample", peak, 0);
    ck("  the release still ends it within 200 ms", done_ms > 0 && done_ms <= 200, 1);
    keyup(dmr, 2);
    ck("marked DMR key-up, repeater channel: highest sample", peak, 0);
    ck("  no walk", walks, 0);
    keyup(dmr | 1u << 31, 0);
    ck("ordinary DMR key-up after it: modulated", peak > 1000, 1);
    keyup((dmr & ~255u) | 2u, 2);
    ck("YSF with the mark (the ARM never sets it there): modulated", peak > 1000, 1);
    keyup(dmr & ~255u, 2);
    ck("D-STAR with the mark: the stock's samples untouched", peak, 3000);
    printf("%s\n", bad ? "WRONG" : "all ok");
    return bad != 0;
}
