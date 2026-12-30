#define MQ_N 24u
static struct { uint8_t cmd, len; uint8_t d[218]; } mq[MQ_N];
static volatile uint8_t mq_wr, mq_rd;          /* counters; the places in mq[] on their own, as 24 does not divide 256: */
static uint8_t mq_wi, mq_ri;
uint32_t mq_cnt[6];                             /* debug: frames in, dropped (full), to DSP, frames out, chunk errors,
                                                   lost markers out */
static uint8_t mq_space(void)
{
    uint8_t used = (uint8_t)(mq_wr - mq_rd);
    return used >= MQ_N ? 0u : (uint8_t)(MQ_N - used);
}
/* shared ring for the DSP (shram, ARM writes only): +0 magic, +4 seq, +5 active, +6 wr, +7 eot; +64: 8 slots of 224
   bytes {mmdvm cmd, n, ctl + frame (n bytes)}. The DSP asks for refills with class 0 cmd 0x67 {seq, rd, ended}. */
#define TQ       ((volatile uint8_t *)0x80001400u)
#define TQ_MAGIC 0x51544D4Du                   /* "MMTQ" */
#define TQ_SLOTS 8u
#define TQ_SLOT  224u
static uint8_t tq_seq, tq_wr, tq_call, tq_eot;
static void tq_fill(uint8_t rd)
{
    unsigned i;
    while ((uint8_t)(tq_wr - rd) < TQ_SLOTS && mq_rd != mq_wr) {
        volatile uint8_t *sl = TQ + 64u + (tq_wr % TQ_SLOTS) * TQ_SLOT;
        const uint8_t *e = &mq[mq_ri].cmd;
        unsigned n = mq[mq_ri].len;
        sl[0] = e[0]; sl[1] = (uint8_t)n;
        for (i = 0; i < n; i++) sl[2 + i] = mq[mq_ri].d[i];
        if (++mq_ri >= MQ_N) mq_ri = 0;
        mq_rd++;
        TQ[6] = ++tq_wr;
        mq_cnt[2]++;
    }
    if (tq_eot && mq_rd == mq_wr) TQ[7] = 1;
}
static void mq_put(uint8_t cmd, const uint8_t *p, unsigned n)
{
    unsigned i;
    if (cmd == CMD_DMR_LOST2 || cmd == CMD_YSF_LOST || cmd == CMD_P25_LOST || cmd == CMD_NXDN_LOST) {
        if (tq_call) { tq_eot = 1; if (mq_rd == mq_wr) TQ[7] = 1; }   /* the DSP ends after the last frame */
        return;
    }
    if (n < 2u || n > sizeof mq[0].d) return;
    if ((uint8_t)(mq_wr - mq_rd) >= MQ_N) mq_cnt[1]++;     /* full: dropped; but the call below has to start */
    else {
        mq[mq_wi].cmd = cmd;
        mq[mq_wi].len = (uint8_t)n;
        for (i = 0; i < n; i++) mq[mq_wi].d[i] = p[i];
        if (++mq_wi >= MQ_N) mq_wi = 0;
        mq_wr++;
        mq_cnt[0]++;
    }
    if (!tq_call) {                             /* a new host call: new ring sequence, first slots now */
        tq_seq++;                               /* first: a late request of the last call must not end this one */
        __asm__ volatile("" ::: "memory");
        tq_call = 1; tq_eot = 0; tq_wr = 0;
        *(volatile uint32_t *)TQ = TQ_MAGIC;
        TQ[5] = 0; TQ[6] = 0; TQ[7] = 0;
        TQ[4] = tq_seq;
        tq_fill(0);
        TQ[5] = 1;
    }
}
void mmdvm_tq_req(const volatile uint8_t *d)   /* task 0xF: class 0 cmd 0x67 {seq, rd, ended} */
{
    if (d[0] != tq_seq || !tq_call) return;
    if (d[2]) { tq_call = 0; TQ[5] = 0; return; }   /* the DSP ended the call: the next frame starts a new one */
    tq_fill(d[1]);
}
