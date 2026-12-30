/* The keying of an MMDVM hotspot call (src/arm/mmdvm.c) with one task cutting in on another: at every access to the state they
 * share, the whole action of another task runs (a header, frame or end from the host, a message or poll of the DSP, menu 997).
 * After each run: PTT released, the next call on the air, the queue empty.   ./hs_race_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
static int keyed;
static int pp_n, pp_target, in_inj, armed, inj_done;
static void inject(void);
static void pp(void) { if (!armed || in_inj) return; if (++pp_n == pp_target) { in_inj = 1; inject(); in_inj = 0; inj_done = 1; } }
static uint32_t mmdvm_cnt[12];
uint8_t mmdvm_term, mmdvm_hot_, mmdvm_term_force;
#define mmdvm_hot (*(pp(), &mmdvm_hot_))
static uint8_t st_mode;
#define HS (pp(), (volatile uint8_t *)0x80001F40u)
#define HSR ((volatile uint8_t *)0x80001F40u)
#define HS_MAGIC 0x53484D4Du
#define FIFO_N 256u
static uint8_t fifo[FIFO_N][12];
static volatile uint16_t fifo_wr, fifo_rd;
static volatile uint8_t term_eot_pending;
static uint8_t hs_seq_, hs_wr, hs_ws;
#define hs_seq (*(pp(), &hs_seq_))
static uint8_t hs_state_; static volatile uint8_t hs_next_;
#define hs_state (*(pp(), &hs_state_))
#define hs_next (*(pp(), &hs_next_))
static uint8_t rx_hdr_a[41];
#define RX_HDR_A rx_hdr_a
static uint32_t dsp_tick;
#define DSP_TICK (*(pp(), &dsp_tick))
static uint8_t ptt[4], sub[8], disp, cls = 3, sm1 = 5, keyrec;
#define PTT_STATE(b) ptt[b]
#define DV_SUB(b) sub[b]
#define DISP_SEL disp
#define BAND_CLASS(b) cls
#define SM1 sm1
#define GPIO01_IN 0x80u
#define KEYREC_PTT keyrec
#define HB_A 1u
static int key_lag, lag_left;
static void inject_ptt(int s) { keyed = s; keyrec = (uint8_t)s; if (s && key_lag) { lag_left = key_lag; return; } ptt[1] = s ? 2 : 0; sub[1] = s ? 3 : 1; lag_left = 0; }
static int pg_busy;
static int pghot_busy(void) { return pg_busy; }
static void pghot_mode0(void) {}
static void hdr_crc(uint8_t *h) { (void)h; }
#include "hs_arm_race.inc"
#define COLD
#define DDRBSS
static uint32_t clk;
static uint32_t now_ms(void) { return clk; }
static int ipc_quiet = 9, trm_on, hot_mode, hot_tap, ht_done, ht_old;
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
static uint8_t mq[16][16]; static int mq_n, mq_hold;
static void deliver(void) { int i; for (i = 0; i < mq_n; i++) mmdvm_dsp_req(mq[i]); mq_n = 0; }
static int mb_send(int cmd, const uint8_t *p, int n) { if (cmd == 0x61 && mq_n < 16) { memset(mq[mq_n], 0, 16); memcpy(mq[mq_n], p, (size_t)n); mq_n++; if (!mq_hold) deliver(); } return 1; }
#include "hs_dsp.inc"

/* DSP-control task on a tick message: pager_poll = pghot_poll (mmdvm_hs_poll first) ... sms_tick -> tick_ask (DSP_TICK = 0) */
static void pager_poll_model(void) { mmdvm_hs_poll(); pp(); DSP_TICK = 0; if (mmdvm_hs_live()) DSP_TICK = 1; }
static void dsp_only(void)
{
    clk += 4; hs_poll |= 7u; hs_tick();
    hq_r = hq_w;
    if (lag_left && --lag_left == 0 && keyed) { ptt[1] = 2; sub[1] = 3; }
}
static void step(int n)
{
    while (n--) {
        dsp_only();
        if (dsp_tick) pager_poll_model();     /* the DSP samples the tick word (really every 50 ms) */
    }
}
static uint8_t F[12] = { 1, 2, 3 }, H[41];
static void talk(int frames) { while (frames--) { term_frame(F); step(5); } }
static void do_eot(void) { hs_neot = 1; pp(); if (!hs_next) term_eot_pending = 1; }   /* as frame(): CMD_DSTAR_EOT */
enum { A_HDR, A_FRAME, A_EOT, A_POLL, A_STEP, A_SAMPLE, A_TOGGLE, A_OFF, A_N };
static const char *an[] = { "hdr", "frame", "eot", "poll", "dspmsg", "dspsample", "toggle", "off" };
static const int task[] = { 0, 0, 0, 1, 1, 3, 2, 2 };
static void act(int a)
{
    switch (a) {
    case A_HDR: hs_header(H); break;
    case A_FRAME: term_frame(F); break;
    case A_EOT: do_eot(); break;
    case A_POLL: pager_poll_model(); break;
    case A_STEP: dsp_only(); break;
    case A_SAMPLE: mq_hold = 1; dsp_only(); mq_hold = 0; break;
    case A_TOGGLE: mmdvm_term_update(0); mmdvm_term_update(2); break;
    case A_OFF: mmdvm_term_update(0); break;
    }
}
static int inj_a;
static void inject(void) { act(inj_a); }
enum { S_IDLE, S_ABORT, S_ONAIR, S_ONAIR_EOT, S_REQWAIT, S_KEYING, S_LAST, S_NEXTWAIT, S_TOT, S_N };
static const char *sn[] = { "idle", "abort", "onair", "onair+eot", "req-wait", "keying", "last-frame", "next-waiting", "tot-pending" };
static void setup(int s)
{
    int i;
    mmdvm_term_update(2); step(5); inject_ptt(0);
    if (s == S_IDLE || s == S_ABORT || 1) { hs_header(H); talk(50); term_eot_pending = 1; step(20); ht_done = 1; step(20); }
    switch (s) {
    case S_ABORT: hs_header(H); talk(20); inject_ptt(0); step(10); break;
    case S_ONAIR: hs_header(H); talk(50); break;
    case S_ONAIR_EOT: hs_header(H); talk(30); for (i = 0; i < 10; i++) term_frame(F); term_eot_pending = 1; break;
    case S_REQWAIT: pg_busy = 1; hs_header(H); talk(5); break;
    case S_KEYING: key_lag = 4; hs_header(H); for (i = 0; i < 20 && hs_state_ != HSS_KEYING; i++) step(1); break;
    case S_LAST: hs_header(H); talk(30); term_eot_pending = 1; step(20); ht_done = 1; break;
    case S_TOT: hs_header(H); talk(50); inject_ptt(0); break;
    case S_NEXTWAIT: hs_header(H); talk(30); for (i = 0; i < 10; i++) term_frame(F); term_eot_pending = 1; hs_header(H);
                     for (i = 0; i < 20; i++) term_frame(F); break;
    }
}
int main(int argc, char **argv)
{
    int s, v, j, t, n = 0, failed = 0;
    if (mmap((void *)0x80001000u, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED
        || mmap((void *)0x01844000u, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    for (s = 0; s < S_N; s++) for (v = 0; v < A_N; v++) for (j = 0; j < A_N; j++) {
        if (task[v] == task[j] || v == A_SAMPLE) continue;
        for (t = 0; t < 400; t++) {            /* t = 0: no injection (victim alone, then the other one after it) */
            pid_t p; int st;
            fflush(stdout);
            p = fork();
            if (p == 0) {
                int bad, mid, end, fin, nxt, menu = v == A_TOGGLE || v == A_OFF || j == A_TOGGLE || j == A_OFF;
                int off = v == A_OFF || j == A_OFF, i;
                memset((void *)0x80001000u, 0, 0x1000);
                setup(s);
                inj_a = j; pp_target = t; pp_n = 0; inj_done = 0; armed = 1;
                act(v);
                armed = 0;
                if (t && !inj_done) _exit(77);
                if (!t) act(j);
                deliver();
                pg_busy = 0;
                talk(50);
                mid = keyed;
                step(4000);                          /* 16 s without the host: everything must be released */
                fin = keyed;
                if (off) mmdvm_term_update(2);
                step(5);
                hs_header(H); talk(50); nxt = keyed;
                term_eot_pending = 1; step(20); ht_done = 1; step(20); end = keyed;
                bad = fin || !nxt || end || fifo_used() || (!menu && !mid && s != S_TOT && (v == A_HDR || j == A_HDR));
                if (bad) printf("%s: %s <- %s @%d: on air %d, 16 s later %d, next call %d, after it %d, places taken %u\n", sn[s], an[v], an[j], t, mid, fin, nxt, end, fifo_used());
                fflush(stdout);
                _exit(bad);
            }
            waitpid(p, &st, 0);
            if (WIFEXITED(st) && WEXITSTATUS(st) == 77) break;
            n++;
            if (!WIFEXITED(st) || WEXITSTATUS(st)) failed++;
        }
    }
    printf("%d runs, %d failed\n", n, failed);
    return failed != 0;
}
