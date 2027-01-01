/* Polite transmit on a DMR repeater: when a key-up is refused, and what the walk does with a repeater that answers but is not
 * for us. The repeater is played at the level of its CACH, LCs and voice bursts, not as a signal.
 *   ./polite_test */
#include "../dsp/hook.c"
#include <stdio.h>
#include <string.h>

uint32_t sim_txcfg[16];
void sim_data(int dt, const uint8_t *b) { (void)dt; (void)b; }
static int bad, last_op, n_op[8];
int sim_walk_op(int op) { last_op = op; n_op[op]++; return 1; }
static void ck(const char *what, int got, int want)
{
    printf("%-78s %d %s\n", what, got, got == want ? "ok" : "WRONG");
    if (got != want) { printf("   wanted %d\n", want); bad++; }
}
#define ME 1234567u
#define TG 262u
static uint32_t mode_of(int b, int slot, int flco) { return 1u | (uint32_t)flco << 8 | (uint32_t)slot << 16 | 1u << 24 | 1u << 28 | 1u << 29 | (uint32_t)b << 30; }
static void target(int b, int slot, int flco, uint32_t dst)
{
    sim_txcfg[0] = TXCFG_MAGIC; sim_txcfg[1] = mode_of(b, slot, flco); sim_txcfg[2] = dst; sim_txcfg[3] = ME;
    sim_txcfg[12] = 145000000u; sim_txcfg[13] = 439562500u; sim_txcfg[15] = 0;
    rxmode_read();
}
static void ms(uint32_t n) { blocks += 2 * n; clk_ms += n; rxs[0]->t += 48 * n; rxs[1]->t += 48 * n; }
/* the repeater on band b says of timeslot ts: busy or not. It does so in the CACH before the other timeslot's burst, as on the air */
static void cach(int b, int ts, int at)
{
    dmr_rx_t *r = rxs[b];
    r->n_cach_ok++; r->cach_ts = r->t; r->cach_tc = ts == 2; r->lc_ts = r->t;     /* and a burst of that slot */
    dl_ok[b] = 1; dl_last_ms[b] = clk_ms;
    po_cach(b, ts == 1, at);
}
static void idle(int b, int n) { while (n--) { cach(b, 1, 0); ms(30); cach(b, 2, 0); ms(30); } }
static void lc(int b, int ts, int dt, int flco, uint32_t dst, uint32_t src) { cach(b, ts, 1); on_lc((void *)(intptr_t)b, dt, flco, 0, dst, src); }
static void voice(int b, int ts) { cach(b, ts, 1); on_event((void *)(intptr_t)b, DMR_EV_VOICE_BURST, rxs[b]->t, 0, 0, 0); }
static void talk(int b, int ts, uint32_t dst, uint32_t src, int n)
{
    lc(b, ts, 1, 0, dst, src); ms(60);
    while (n--) { voice(b, ts); ms(60); }
}
static void hang(int b, int ts, uint32_t dst, uint32_t src, int n) { while (n--) { lc(b, ts, 2, 0, dst, src); ms(60); } }
static void fresh(void)
{
    init_all(); memset(slot_lc, 0, sizeof slot_lc); sl_on[0] = sl_on[1] = 0; own_ok = 0;
    clk_ms = 100000; blocks = 200000; ch_hz[0] = ch_hz[1] = 0;
    target(1, 2, 0, TG);
    rxs[1]->cc_want = 1; rxs[1]->cc_rx = 1; rxs[1]->cc_t = rxs[1]->t = 48000u;
}
static void own_call(void) { txcfg_read(); tx_slot = 2; walk_st = W_OFF; tx_align(); dl_last_ms[1] = clk_ms; }

int main(void)
{
    setenv("SIM_RXM", "1,1", 1); setenv("SIM_CC", "1", 1);
    inited = 1;
    fresh();
    ck("nothing heard: go ahead (wake-up)", po_state(), 0);
    voice(1, 2); dl_ok[1] = 0;
    ck("voice, but no repeater's downlink (simplex): go ahead", po_state(), 0);

    fresh(); idle(1, 10);
    ck("repeater idle: go ahead", po_state(), 0);
    fresh(); idle(1, 3); talk(1, 2, 91, 7654321, 20);
    ck("other talkgroup talks on our slot: busy", po_state(), PO_BUSY);
    ck("  on the other timeslot: go ahead", (target(1, 1, 0, TG), po_state()), 0);
    ck("  on the other band: go ahead", (target(0, 2, 0, TG), po_state()), 0);
    fresh(); idle(1, 3); talk(1, 2, TG, 7654321, 20);
    ck("our talkgroup, but somebody talks: busy", po_state(), PO_BUSY);
    lc(1, 2, 2, 0, TG, 7654321);
    ck("  terminator heard: the answer may come at once", po_state(), 0);
    hang(1, 2, TG, 7654321, 30);
    ck("  all through its hang time", po_state(), 0);
    fresh(); idle(1, 3); talk(1, 2, 91, 7654321, 20); hang(1, 2, 91, 7654321, 30);
    ck("hang time of another talkgroup: busy", po_state(), PO_BUSY);
    idle(1, 1);
    ck("  repeater says idle again: go ahead", po_state(), 0);
    fresh(); talk(1, 2, 91, 7654321, 20);
    ck("AT bit never seen idle: voice still counts", po_state(), PO_BUSY);
    hang(1, 2, 91, 7654321, 100);
    ck("  a busy bit that is never cleared alone does not lock us out", po_state(), 0);
    fresh(); idle(1, 3); cach(1, 2, 1);
    ck("a single busy reading: not yet", po_state(), 0);
    ms(60); cach(1, 2, 1);
    ck("  two in a row, nobody heard: busy", po_state(), PO_BUSY);
    ms(900); dl_last_ms[1] = clk_ms;
    ck("  0.9 s old: forgotten", po_state(), 0);

    /* recorded: a call on TS1, the hang time after it: AT 1 in every CACH with TC 1, 0 with TC 0 */
    { int k; fresh(); for (k = 0; k < 20; k++) { dl_ok[1] = 1; dl_last_ms[1] = clk_ms; po_cach(1, 1, k > 5); ms(30); po_cach(1, 0, 0); ms(30); } }
    ck("as recorded, TS1 in use: TS2 is free", po_state(), 0);
    ck("  TS1 is busy", (target(1, 1, 0, TG), po_state()), PO_BUSY);
    fresh(); idle(1, 3); talk(1, 2, TG, 7654321, 10); ms(300);
    ck("fade of 0.3 s in a call: still busy", po_state(), PO_BUSY);
    fresh(); idle(1, 3); talk(1, 2, 91, 7654321, 10); ms(1100);
    ck("downlink gone for 1.1 s: go ahead", po_state(), 0);

    fresh(); target(1, 2, 3, 7654321); idle(1, 3); lc(1, 2, 2, 3, ME, 7654321); ms(60); lc(1, 2, 2, 3, ME, 7654321);
    ck("private call to us has ended, hang time: we may answer", po_state(), 0);
    fresh(); target(1, 2, 3, 7654321); idle(1, 3); lc(1, 2, 2, 3, 1111111, 7654321); ms(60); lc(1, 2, 2, 3, 1111111, 7654321);
    ck("private call of his to somebody else: busy", po_state(), PO_BUSY);

    fresh(); idle(1, 3); own_call(); talk(1, 2, TG, ME, 5);
    ck("the repeater's echo of our own call: go ahead", po_state(), 0);
    hang(1, 2, TG, ME, 5);
    ck("  and its hang time", po_state(), 0);
    fresh(); idle(1, 3); own_call(); cach(1, 2, 1); ms(60); cach(1, 2, 1);
    ck("our own call's hang time without a readable LC", po_state(), 0);

    fresh(); idle(1, 3); rxs[1]->cc_rx = 5; rxs[1]->cc_t = rxs[1]->t;
    ck("another colour code: refused", po_state(), PO_CC);
    ms(1100); idle(1, 1);
    ck("  not confirmed for 1.1 s: go ahead", po_state(), 0);
    fresh(); idle(1, 3); rxs[1]->cc_rx = -1;
    ck("colour code not read yet: go ahead", po_state(), 0);

    fresh(); idle(1, 3); talk(1, 2, 91, 7654321, 3); sim_txcfg[13] = 438225000u; rxmode_read(); dl_ok[1] = 1; dl_last_ms[1] = clk_ms;
    ck("channel changed: nothing carried over", po_state(), 0);
    sim_txcfg[1] = 2; rxmode_read();
    ck("not a DMR target: never", po_state(), 0);


    /* the key-up the ARM refused: the DSP asks for the release while "on the air", then for the deny beep, once */
    {
        int16_t o[24];
        int i;
        fresh(); sim_txcfg[15] = 1; memset(o, 0, sizeof o); memset(n_op, 0, sizeof n_op); sim_walk_arm[0] = WALK_MAGIC; sim_walk_arm[1] = 0;
        tx_last_tsc = read_tsc() - 2 * TX_GAP_CYC; walk_req = 0; walk_st = W_OFF;
        tx_common(o, 1);
        ck("refused key-up: nothing of ours is generated", tx_on, 0);
        ck("  release asked for", walk_st, W_DENY);
        tx_last_tsc = read_tsc(); walk_tick(); ck("  DROP", last_op, WOP_DROP);
        for (i = 0; i < 24; i++) if (o[i]) bad++;
        tx_last_tsc = read_tsc() - 2 * TX_GAP_CYC; walk_req = now_ms() - 100; walk_tick();
        ck("  back in receive: FAIL (deny beep)", last_op, WOP_FAIL);
        ck("  done", walk_st, W_OFF);
        walk_req = now_ms() - 100; walk_tick(); ck("  once", n_op[WOP_FAIL], 1);
        walk_st = W_DENY; sim_walk_arm[1] = 1; walk_req = now_ms() - 100; walk_tick();
        ck("  PTT let go already: no beep", n_op[WOP_FAIL], 1);
        sim_txcfg[15] = 0; walk_st = W_OFF; tx_last_tsc = read_tsc() - 2 * TX_GAP_CYC; tx_common(o, 1);
        ck("  the next key-up, not refused, is ours", tx_on, 1);
    }
    /* the walk: the repeater comes up, but busy or with another colour code */
    {
        int k;
        for (k = 0; k < 4; k++) {
            static const char *const w[4] = { "walk: repeater answers, free: permit", "walk: it answers with another colour code: deny",
                "walk: our slot is taken there: deny", "walk: taken during the permit beep: deny" };
            fresh(); txcfg_read(); sim_walk_arm[1] = 0; px_on = 0; memset(n_op, 0, sizeof n_op);
            tx_last_tsc = read_tsc() - 2 * TX_GAP_CYC;
            now_ms(); walk_st = W_LISTEN; walk_t0 = clk_ms - 10; walk_req = clk_ms - 100;
            idle(1, 1); dl_last_ms[1] = clk_ms;
            if (k == 1) { rxs[1]->cc_rx = 5; rxs[1]->cc_t = rxs[1]->t; }
            if (k == 2) talk(1, 2, 91, 7654321, 1);
            walk_tick();
            if (k == 3) { talk(1, 2, 91, 7654321, 4); walk_req = clk_ms - 100; walk_tick(); }
            ck(w[k], walk_st, k ? W_FAIL : W_PERMIT);
        }
    }
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
