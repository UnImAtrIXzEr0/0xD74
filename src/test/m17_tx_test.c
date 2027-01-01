/* Host test for m17_tx / m17_rx: an M17 voice call rendered to 48 kHz baseband and received by
 * dmr_rx (front end) + m17_rx: LSF callsigns, stream frames, Codec2 payload bytes compared with what was sent.
 *   m17_tx_test [-n noise_rms] [-i] [-late seconds] [-meta] [-type hex] [-after hex] [-fade ms] [-ecd 1..3] [-nosync] [-1] [-busy] [-z seconds] [baseband.wav]
 *   -meta: the sender changes META with every superframe, as position or text in it does
 *   -type: the call's TYPE field; no voice may come out if m17_type_mute says so
 *   -after: before it another caller's with this TYPE, left in the middle: the receiver stands still (squelch closed)
 *           until this call; with -late its LSF is lost too
 *   -ecd: a repeater N0CALL relays N7ORIG (Extended Callsign Data): 1 from the LSF on, 2 only from the third superframe on, in
 *         turn with text and with an empty field, 3 as 1, and N8NEXT follows within the call without an LSF
 *   -nosync: noise in place of every fifth frame's sync word: these frames are read all the same (all but 2)
 *   -1: one decode stage per block, as on the DSP; -busy: and none at all in one block of ten or the one after it
 *   -fade: noise in place of the signal for that long, once a second: no wrong voice, no end of the call, and the voice goes
 *          on with the first whole frame (up to 200 ms, the 6 frames of the time limit) */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "../dmr_rx.h"
#include "../ysf_rx.h"
#include "../m17_rx.h"
#include "../m17_tx.h"

#define NV 480                                  /* Codec2 frames sent (6 s) */
static uint8_t sent[NV + 64][8];
static int ns, nr, nmatch, nwrong, first_ok = -1;
static uint32_t seed = 4242;
static uint8_t rnd8(void) { seed = seed * 1103515245u + 12345u; return (uint8_t)(seed >> 16); }
static int one_stage, busy, nosync;
static FILE *c2f;                               /* -c2 file: real Codec2 3200 frames instead of random bytes */
static void vsrc(void *c, uint8_t c2[8])
{
    (void)c;
    if (c2f && fread(c2, 1, 8, c2f) == 8) { }
    else for (int i = 0; i < 8; i++) c2[i] = rnd8();
    memcpy(sent[ns < NV + 63 ? ns : NV + 63], c2, 8); ns++;
}
static void vquiet(void *c, uint8_t c2[8]) { (void)c; memset(c2, 0, 8); }
#include "fmchan.h"
static fmchan_t fmc; static double cn_db = -1; static int cn_seed = 1;   /* -cn dB [-seed n]: through an FM channel with noise */
static int fade, garble; /* ms */
static int canf;         /* -can n: the receiver plays Channel Access Number n only */
static int m17ch;        /* -m17ch: as on a channel that is M17 only: the matched filter of the specification */
static int late_skip;   /* frames the receiver missed at the start (late entry) */
static void vcb(void *c, const uint8_t c2[8])
{
    (void)c;
    int k = nr;
    while (k < ns && memcmp(c2, sent[k], 8) && k < (fade || garble || nosync || cn_db >= 0 ? nr : late_skip) + 64) k++;   /* align after a late start */
    if (k < ns && !memcmp(c2, sent[k], 8)) { nmatch++; if (first_ok < 0) first_ok = k; nr = k; }
    else if (fade || garble || cn_db >= 0) { nwrong++; return; }
    else if (nr >= ns) return;                    /* the end of a call before this one (-after) */
    nr++;
}
static m17_rx_t mr;
static int ncall[4]; static char got_src[12], got_dst[12];
static int npos; static uint8_t got_pos[6];
static void ccb(void *c, int k, const char *s, const char *d, uint16_t type)
{
    (void)c;
    if (k >= 0 && k < 4) ncall[k]++;
    if (k == 4) { printf("  call text: \"%s\"\n", mr.text); return; }
    if (k == 5) { npos++; memcpy(got_pos, mr.pos, 6); printf("  position: %02X%02X%02X %02X%02X%02X\n", mr.pos[0], mr.pos[1], mr.pos[2], mr.pos[3], mr.pos[4], mr.pos[5]); return; }
    if (k != 2) { strcpy(got_src, s); strcpy(got_dst, d); printf("  call %s: %s -> %s type %04X\n", k == 3 ? "caller" : k ? "late entry" : "LSF", s, d, type); }
}
static void wav_hdr(FILE *f, unsigned n)
{
    unsigned v; unsigned short s;
    fwrite("RIFF", 1, 4, f); v = 36 + n * 2; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); fwrite(&s, 2, 1, f);
    v = 48000; fwrite(&v, 4, 1, f); v = 96000; fwrite(&v, 4, 1, f); s = 2; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = n * 2; fwrite(&v, 4, 1, f);
}
static double noise_rms; static int invert;
static uint32_t nseed = 777;
static double gauss(void)
{
    double u1, u2;
    nseed = nseed * 1664525u + 1013904223u; u1 = ((nseed >> 8) + 1.0) / 16777217.0;
    nseed = nseed * 1664525u + 1013904223u; u2 = (nseed >> 8) / 16777216.0;
    return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}
static dmr_rx_t fe; static ysf_rx_t ys;
static int rx_on = 1;
static void rx_block(int16_t *b)
{
    for (int i = 0; i < 24; i++) {
        double v = b[i] * (invert ? -1.0 : 1.0) + noise_rms * gauss();
        if (cn_db >= 0) v = fmchan(&fmc, v);
        b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (!rx_on) return;
    dmr_rx_process(&fe, b, 24); ysf_rx_block(&ys); m17_rx_block(&mr);
    if (busy) {
        static int hold;
        nseed = nseed * 1664525u + 1013904223u;
        if (hold) { hold--; return; }
        if ((nseed >> 16) % 10 == 0) { hold = 1; return; }
    }
    if (one_stage) { if (!ysf_rx_service(&ys)) m17_rx_service(&mr); }   /* as the DSP hook: one stage per block */
    else while (ysf_rx_service(&ys) | m17_rx_service(&mr));
}

int main(int argc, char **argv)
{
    static m17_tx_t tx;
    static int16_t all[48000 * 20];
    unsigned na = 0;
    int16_t b[24];
    int nfade = 0, blocks = 0, stopped = 0, fails = 0, ai = 1;
    double late = 0, zs = 0;
    int ecd = 0, meta = 0, pos = 0, type = M17_TYPE_VOICE_3200, mute, after = -1;
    /* TYPE -> 0 play, 1 data, 2 encrypted */
    static const uint16_t ty[][2] = {
        { 0x0005, 0 }, { 0x0025, 0 }, { 0x0785, 0 },                    /* voice; position in META; CAN 15 */
        { 0xC005, 0 }, { 0x1005, 0 }, { 0x2E05, 0 }, { 0xF785, 0 },     /* voice with random upper bits (M17Gateway) */
        { 0x0000, 1 }, { 0x0004, 1 }, { 0x0001, 1 }, { 0xC001, 1 },     /* a packet's LSF, a reserved data type: not voice (2.2.0) */
        { 0x0003, 1 }, { 0x0007, 1 }, { 0xC003, 1 }, { 0x000D, 2 }, { 0x0015, 2 }, { 0x001D, 2 }, { 0xC00D, 2 },
        { 0x2000, 0 }, { 0x2010, 0 }, { 0x2035, 0 }, { 0x2107, 0 }, { 0x200D, 0 },     /* spec 3: voice, META, CAN, signed */
        { 0x1000, 1 }, { 0x3000, 1 }, { 0x2200, 2 }, { 0x28F0, 2 }, { 0x2C03, 2 } };
    while (ai < argc && argv[ai][0] == '-') {
        if (!strcmp(argv[ai], "-n") && ai + 1 < argc) { noise_rms = atof(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-late") && ai + 1 < argc) { late = atof(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-z") && ai + 1 < argc) { zs = atof(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-fade") && ai + 1 < argc) { fade = atoi(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-ecd") && ai + 1 < argc) { ecd = atoi(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-i")) { invert = 1; ai++; }
        else if (!strcmp(argv[ai], "-meta")) { meta = 1; ai++; }
        else if (!strcmp(argv[ai], "-pos")) { pos = 1; ai++; }
        else if (!strcmp(argv[ai], "-cn") && ai + 1 < argc) { cn_db = atof(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-seed") && ai + 1 < argc) { cn_seed = atoi(argv[ai + 1]); nseed = (uint32_t)cn_seed * 7919u; ai += 2; }
        else if (!strcmp(argv[ai], "-can") && ai + 1 < argc) { canf = atoi(argv[ai + 1]) + 1; ai += 2; }
        else if (!strcmp(argv[ai], "-m17ch")) { m17ch = 1; ai++; }
        else if (!strcmp(argv[ai], "-garble") && ai + 1 < argc) { garble = atoi(argv[ai + 1]); ai += 2; }
        else if (!strcmp(argv[ai], "-type") && ai + 1 < argc) { type = (int)strtol(argv[ai + 1], 0, 16); ai += 2; }
        else if (!strcmp(argv[ai], "-after") && ai + 1 < argc) { after = (int)strtol(argv[ai + 1], 0, 16); ai += 2; }
        else if (!strcmp(argv[ai], "-nosync")) { nosync = 1; ai++; }
        else if (!strcmp(argv[ai], "-busy")) { one_stage = busy = 1; ai++; }
        else if (!strcmp(argv[ai], "-1")) { one_stage = 1; ai++; }
        else if (!strcmp(argv[ai], "-c2") && ai + 1 < argc) { c2f = fopen(argv[ai + 1], "rb"); ai += 2; }
        else { fprintf(stderr, "usage: m17_tx_test [-n noise] [-i] [-late s] [-meta] [-type hex] [-after hex] [-fade ms] [-ecd 1..3] [-nosync] [-1] [-busy] [-z s] [baseband.wav]\n"); return 2; }
    }
    dmr_rx_init(&fe, 0, 0, 0); fe.dmr_off = 0;
    ysf_rx_init(&ys, &fe, 0, 0, 0);
    m17_rx_init(&mr, &fe, vcb, ccb, 0);
    dmr_rx_filter(&fe, m17ch);
    mr.can_flt = canf;
    if (zs > 0) {
        if (noise_rms == 0) noise_rms = 3000;
        for (long k = 0; k < (long)(zs * 2000); k++) { memset(b, 0, sizeof b); rx_block(b); }
        printf("noise %.0f s: syncs %u, LSF ok %u bad %u, stream %u, LICH ok %u bad %u, dropped %u, calls %d/%d/%d, voice frames %u\n",
               zs, mr.n_sync, mr.n_lsf_ok, mr.n_lsf_bad, mr.n_str, mr.n_lich_ok, mr.n_lich_bad, mr.n_drop,
               ncall[0], ncall[1], ncall[2], mr.n_vframes);
        printf(mr.n_vframes || ncall[0] || ncall[1] ? "FAILED\n" : "PASS\n");
        return mr.n_vframes != 0;
    }
    for (unsigned i = 0; i < sizeof ty / sizeof ty[0]; i++)
        if (m17_type_mute(ty[i][0]) != ty[i][1]) { printf("FAIL: TYPE %04X: %d\n", ty[i][0], m17_type_mute(ty[i][0])); fails++; }
    if (m17_type_can(0x0785) != 15 || m17_type_can(0x2007) != 7 || m17_type_can(0xC005) != 0) { printf("FAIL: CAN\n"); fails++; }
    if (after >= 0) {
        memset(&tx, 0, sizeof tx);
        m17_call_encode("N1CALL", tx.lsf.src); m17_call_encode("M17-672 E", tx.lsf.dst);
        tx.lsf.type[0] = (uint8_t)(after >> 8); tx.lsf.type[1] = (uint8_t)after;
        tx.n_pre = 1; tx.amp = 8000.0f; tx.voice = vquiet;
        for (int i = 0; i < 400; i++) { memset(b, 0, sizeof b); rx_block(b); }
        m17_tx_start(&tx);
        for (int i = 0; i < 4000; i++) { m17_tx_render(&tx, b, 24); rx_block(b); }
        if (strcmp(got_src, "N1CALL")) { printf("FAIL: first call\n"); fails++; }
        while (m17_rx_service(&mr)) ;
        rx_on = 0; nr = nmatch = 0; first_ok = -1; mr.n_vframes = 0; ncall[1] = 0;
    }
    memset(&tx, 0, sizeof tx);
    m17_call_encode("N0CALL", tx.lsf.src);
    m17_call_encode("M17-672 E", tx.lsf.dst);
    tx.lsf.type[0] = (uint8_t)(type >> 8); tx.lsf.type[1] = (uint8_t)type;
    mute = m17_type_mute((unsigned)type) != 0 || (canf && m17_type_can((unsigned)type) != (unsigned)(canf - 1));
    if (ecd == 1 || ecd == 3) { tx.lsf.type[1] |= 0x40; m17_call_encode("N7ORIG", tx.lsf.meta); }
    if (pos) {   /* -pos: GNSS Position Data in META (52.375 N, 9.732 E), the longitude moving with every superframe */
        static const uint8_t g[14] = { 0xF2, 0x80, 0, 0x4A, 0x7D, 0x27, 0x06, 0xEB, 0xC4, 0, 0, 0, 0, 0 };
        memcpy(tx.lsf.meta, g, 14); tx.lsf.type[1] |= m17_type_v3((unsigned)type) ? 0x10 : 0x20;
    }
    tx.n_pre = 1; tx.amp = 8000.0f; tx.voice = vsrc;
    late_skip = (int)(late / 0.02);
    if (cn_db >= 0) fmchan_init(&fmc, cn_db, 2400.0, 8000.0, (uint32_t)cn_seed);
    for (int i = 0; i < 400; i++) { memset(b, 0, sizeof b); rx_block(b); }
    m17_tx_start(&tx);
    for (;;) {
        if (!stopped && ns >= NV) { m17_tx_stop(&tx); stopped = 1; }
        if (meta && tx.phase == M17_TX_STREAM && tx.si >= M17_SYMS && tx.fn && tx.fn % 6 == 0) {
            tx.lsf.meta[0] = (uint8_t)(tx.fn / 6); tx.lsf.meta[3] ^= 0x5A; tx.lsf.meta[12] = (uint8_t)(tx.fn / 6);
            m17_lsf_set_crc(&tx.lsf);
        }
        if (pos && tx.phase == M17_TX_STREAM && tx.si >= M17_SYMS && tx.fn && tx.fn % 6 == 0) { tx.lsf.meta[8] = (uint8_t)(0xC4 + tx.fn / 6); m17_lsf_set_crc(&tx.lsf); }
        if (ecd > 1 && tx.phase == M17_TX_STREAM && tx.si >= M17_SYMS && tx.fn && tx.fn % 6 == 0) {
            int sf = tx.fn / 6;
            memset(tx.lsf.meta, 0, 14); tx.lsf.type[1] = (uint8_t)(type | 0x40);
            if (ecd == 3) m17_call_encode(sf < 10 ? "N7ORIG" : "N8NEXT", tx.lsf.meta);
            else if (sf < 3 || sf % 3 == 1) { tx.lsf.type[1] = (uint8_t)type; memcpy(tx.lsf.meta, "\x11Hello", 6); }
            else if (sf % 3 == 0) m17_call_encode("N7ORIG", tx.lsf.meta);      /* else empty */
            m17_lsf_set_crc(&tx.lsf);
        }
        m17_tx_render(&tx, b, 24);
        if (na + 24 <= sizeof all / 2) { memcpy(all + na, b, sizeof b); na += 24; }
        rx_on = blocks * 24 / 48000.0 >= late;
        if (nosync && tx.phase == M17_TX_STREAM && tx.fn > 3 && tx.fn % 5 == 0 && tx.si >= 4 && tx.si < 14)     /* the filter's delay */
            for (int i = 0; i < 24; i++) b[i] = (int16_t)(5000 * gauss());
        if (fade && ns < NV - 40 && blocks % 2000 >= 1000 + blocks / 2000 * 13 && blocks % 2000 < 1000 + blocks / 2000 * 13 + 2 * fade) {   /* another phase each time */
            for (int i = 0; i < 24; i++) { double v = 9000 * gauss(); b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
            if (blocks % 2000 == 1000 + blocks / 2000 * 13) nfade++;
        }
        /* -garble: the same, but the sync words come through: the call goes on however long (specification 2.2.0) */
        if (garble && ns < NV - 40 && tx.phase == M17_TX_STREAM && blocks % 2000 >= 1000 && blocks % 2000 < 1000 + 2 * garble
            && !(tx.si >= 2 && tx.si < 16))
            for (int i = 0; i < 24; i++) { double v = 9000 * gauss(); b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
        rx_block(b);
        blocks++;
        if (tx.phase == M17_TX_DONE && !tx.live) break;
        if (blocks > 48000 * 20 / 24) { printf("FAIL: never finished\n"); return 1; }
    }
    rx_on = 1;
    for (int i = 0; i < 600; i++) { memset(b, 0, sizeof b); rx_block(b); }
    printf("tx: frames %u, Codec2 frames %u (%.2f s)\n", tx.n_frames, tx.n_vframes, blocks * 24 / 48000.0);
    printf("rx: syncs %u fly %u, LSF ok %u bad %u, stream %u, LICH ok %u bad %u, dropped %u, late %u, end %u, voice %u, pol %d\n",
           mr.n_sync, mr.n_fly, mr.n_lsf_ok, mr.n_lsf_bad, mr.n_str, mr.n_lich_ok, mr.n_lich_bad, mr.n_drop, mr.n_late,
           mr.n_end, mr.n_vframes, mr.pol);
    printf("voice: %d of %d sent frames received exact (first match at %d)\n", nmatch, ns, first_ok);
    if (cn_db >= 0) { printf("C/N %.1f dB: %d right %d wrong of %d\n", cn_db, nmatch, nwrong, ns); return 0; }
    if (ecd) {                                       /* calls: LSF or late entry, then the caller or the next call */
        const char *who = ecd == 3 ? "N8NEXT" : "N7ORIG";
        if (!strcmp(got_src, who)) strcpy(got_src, "N0CALL");
        else { printf("FAIL: caller '%s', not %s\n", got_src, who); fails++; }
        if (ncall[3] != (ecd == 2) || ncall[0] + ncall[1] != (ecd == 3 ? 2 : 1)) { printf("FAIL: calls %d %d %d\n", ncall[0], ncall[1], ncall[3]); fails++; }
    }
    if (strcmp(got_src, "N0CALL") || strcmp(got_dst, "M17-672 E")) { printf("FAIL: callsigns '%s' '%s'\n", got_src, got_dst); fails++; }
    if (garble) {
        printf("payload unreadable for %d ms at a time: %d frames missing, %u ends, %d late entries\n", garble, ns - nmatch, mr.n_end, ncall[1]);
        if (nwrong || mr.n_end != 1 || ncall[1] || ncall[0] != 1) { printf("FAIL: the call did not go on\n"); fails++; }
    } else if (fade) {
        int lost = 2 * (fade / 40 + 2) * nfade;       /* the frames it touches */
        printf("fades %d of %d ms: %d frames missing (at most %d), %d wrong, %u ends\n", nfade, fade, ns - nmatch, lost, nwrong, mr.n_end);
        if (nwrong || mr.n_end != 1 || ns - nmatch > lost) { printf("FAIL: fades\n"); fails++; }
    } else if (nosync) {
        if (ns - nmatch > (busy ? 10 : 4) || mr.n_end != 1) { printf("FAIL: frames without their sync word\n"); fails++; }
    } else if (noise_rms == 0 && late == 0) {
        if (mr.n_lsf_ok != (after >= 0 ? 2u : 1u) || mr.n_end != 1) { printf("FAIL: LSF / end\n"); fails++; }
        if (nmatch != (mute ? 0 : ns)) { printf("FAIL: voice\n"); fails++; }
    }
    /* after a voice call and without its LSF, the call is known at its 6th or 7th frame */
    if (mute && mr.n_vframes > (after >= 0 && late > 0 ? 14u : 0u)) { printf("FAIL: voice frames of a call that is none\n"); fails++; }
    if (late > 0 && (ncall[1] != 1 || (!mute && nmatch < ns - late_skip - 24))) { printf("FAIL: late entry\n"); fails++; }
    /* a position: told once in a call of 6 s (the first; a moved one only 10 s later), the one on the air then */
    if (npos != (pos && !mute ? 1 : pos ? npos : 0) || (pos && npos && (memcmp(got_pos, "\x4A\x7D\x27\x06\xEB", 5) || (late == 0 && got_pos[5] != 0xC4)))) { printf("FAIL: position told %d times\n", npos); fails++; }
    if (argc > ai) { FILE *w = fopen(argv[ai], "wb"); wav_hdr(w, na); fwrite(all, 2, na, w); fclose(w); }
    printf(fails ? "FAILED\n" : "PASS\n");
    return fails != 0;
}
