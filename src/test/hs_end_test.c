/* The end of an MMDVM host call when the host does not send one (killed, cable pulled) or menu 997 is changed during it.
 * Both sides of the shared block are cut out of the sources (hs_arm.inc: src/arm/mmdvm.c, hs_dsp.inc: src/dsp/hook.c) and
 * run against each other, 4 ms a step; the stock key flow is a stub.   ./hs_end_test   (Linux: the block is mapped at its
 * address on the radio) */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

static int bad, keyed;                                    /* keyed: our simulated PTT */
/* ---- ARM ---- */
static uint32_t mmdvm_cnt[12];
uint8_t mmdvm_term, mmdvm_hot, mmdvm_term_force;
static uint8_t st_mode;
#define HS ((volatile uint8_t *)0x80001F40u)
#define HS_MAGIC 0x53484D4Du
#define FIFO_N 256u
static uint8_t fifo[FIFO_N][12];
static volatile uint16_t fifo_wr, fifo_rd;
static volatile uint8_t term_eot_pending;
static uint8_t hs_seq, hs_wr, hs_ws;
static uint8_t rx_hdr_a[41];
#define RX_HDR_A rx_hdr_a
static uint32_t dsp_tick;
#define DSP_TICK dsp_tick
static uint8_t ptt[4], sub[8], disp, cls = 3, sm1 = 5, keyrec;
#define PTT_STATE(b) ptt[b]
#define DV_SUB(b) sub[b]
#define DISP_SEL disp
#define BAND_CLASS(b) cls
#define SM1 sm1
#define GPIO01_IN 0x80u
#define KEYREC_PTT keyrec
#define HB_A 1u
static void inject_ptt(int s) { keyed = s; ptt[1] = s ? 2 : 0; sub[1] = s ? 3 : 1; keyrec = (uint8_t)s; }
static int pghot_busy(void) { return 0; }
static void pghot_mode0(void) {}
static void hdr_crc(uint8_t *h) { (void)h; }
#include "hs_arm.inc"
/* ---- DSP ---- */
#define COLD
#define DDRBSS
static uint32_t clk;
static uint32_t now_ms(void) { return clk; }
static int ipc_quiet = 9, trm_on, hot_mode, hot_tap, ht_done;
static uint8_t t_mode, trm_kind, hq_eot, hq[8][12], hq_r, hq_w, tf_lost;
#define HQ_N 8u
static uint32_t t_txq_r, t_txq_w, t_tx, tfq_r, tfq_w, hrq_r, hrq_w;
static void term_tx_send(void) {} static void tf_send(void) {} static void hr_send(void) {}
static int t_w, t_pend, t_new, t_sig;
static uint32_t t_end_ms, term_stat[6];
static int term_call;
static int16_t t_soft[9][72];
#define HS_ADDR 0x80001F40u
static uint8_t hs_seq_seen, hs_rd, hs_rs, hs_active, hs_frame[9];
static uint32_t hs_req_ms, hs_play_ms, hs_poll, hs_stat[6];
static const uint8_t ambe_null[9] = { 0x9E, 0x8D, 0x32, 0x88, 0x26, 0x1A, 0x3F, 0x61, 0xE8 };
static int mb_send(int cmd, const uint8_t *p, int n) { uint8_t d[16]; memset(d, 0, 16); memcpy(d, p, (size_t)n); if (cmd == 0x61) mmdvm_dsp_req(d); return 1; }
#include "hs_dsp.inc"

static void step(int n)                                   /* n x 4 ms */
{
    while (n--) {
        clk += 4; hs_poll |= 7u; hs_tick();
        hq_r = hq_w;                                      /* the frames go on the air */
        if (term_call == 2 && (int32_t)(clk - t_end_ms) >= 0) term_call = 0;       /* term_dec */
        if (dsp_tick) { dsp_tick = 0; mmdvm_hs_poll(); }  /* the DSP calls the DSP-control task */
    }
}
static void talk(int frames) { uint8_t f[12] = { 1, 2, 3 }; while (frames--) { term_frame(f); step(5); } }
/* n numbered frames, the host 10 ahead; 5 s of them take the 8-bit frame counters round: how many came out of order? */
static int order(int n, int hot)
{
    int sent = 0, seen = 0, wrong = 0, i, v;
    uint8_t f[12] = { 0 };
    while (seen < n) {
        while (sent < n && sent < seen + 10) { f[0] = (uint8_t)(sent >> 8); f[1] = (uint8_t)sent; term_frame(f); sent++; }
        if (hot) {
            uint8_t r = hq_w;
            clk += 4; hs_poll |= 7u; hs_tick();
            for (; r != hq_w; r++, seen++) wrong += (hq[r % HQ_N][0] << 8 | hq[r % HQ_N][1]) != seen;
            hq_r = hq_w;
        } else {
            uint32_t c = hs_stat[1];
            step(1);
            if (hs_stat[1] == c) { if (clk > 4000000u) return -1; continue; }
            for (v = i = 0; i < 16; i++) v = v << 1 | (t_soft[t_w][i] == 10);
            wrong += v != seen++;
        }
        if (clk > 4000000u) return -1;
    }
    return wrong;
}
static void ck(const char *w, int got, int want) { printf("%-76s %d %s\n", w, got, got == want ? "ok" : "WRONG"); if (got != want) bad++; }
int main(void)
{
    uint8_t h[41] = { 0 };
    if (mmap((void *)0x80001000u, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED
        || mmap((void *)0x01844000u, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    mmdvm_term_update(1); step(5);
    term_header(h);
    ck("terminal: 14 s of a call, frames out of order", order(700, 0), 0);
    term_eot_pending = 1; step(150);
    term_header(h); talk(50);
    ck("terminal: a call plays on band A", term_call, 1);
    term_eot_pending = 1; step(150);
    ck("  the host's end frees band A", term_call, 0);
    term_header(h); talk(50); step(250);
    ck("terminal: a pause of 1 s in the host's network is no end", term_call, 1);
    talk(50);
    ck("  and the call goes on", term_call, 1);
    step(800);
    ck("terminal: the host is gone for 3.2 s: band A is free", term_call, 0);
    term_header(h); talk(50);
    ck("  the next call plays", term_call, 1);
    mmdvm_term_update(0); step(100);
    ck("terminal: menu 997 off during a call: band A is free", term_call, 0);
    mmdvm_term_update(1); step(5); term_header(h); talk(20); mmdvm_term_update(2); step(100);
    ck("terminal: menu 997 to hotspot during a call: band A is free", term_call, 0);

    inject_ptt(0); hs_header(h); talk(50);
    ck("hotspot: a call is on the air", keyed, 1);
    step(800);
    ck("  the host is gone: released", keyed, 0);
    hs_header(h);
    ck("hotspot: 14 s of a call, frames out of order", order(700, 1), 0);
    talk(50);
    ck("hotspot: the next call is on the air", keyed, 1);
    mmdvm_term_update(0); step(100);
    ck("hotspot: menu 997 off during a call: released", keyed, 0);
    inject_ptt(0); mmdvm_term_update(2); step(5); hs_header(h); talk(50);
    ck("  on again: the next call goes on the air", keyed, 1);
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
