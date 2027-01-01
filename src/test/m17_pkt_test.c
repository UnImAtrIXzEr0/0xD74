/* Host test for M17 Packet Mode and the text in a call's META field: m17_tx -> 48 kHz baseband -> dmr_rx (front end) + m17_rx.
 *   m17_pkt_test [-n noise_rms] [-i] [-m17ch] [-1] [-busy] [-seed n] [-ppm n]
 *   -ppm: the sender's symbol clock is off by so much (packets only)
 * Texts of many lengths as packets, each received once and byte for byte, also one longer than the receiver keeps; a packet
 * with a frame destroyed is not delivered and the next one is; a voice call right after a packet plays; a packet of another
 * type than a text comes through as it is; a call's text of 1 to 4 blocks is told once, also to a receiver that came late.
 * With -n the counts are printed and only wrong deliveries fail. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "../dmr_rx.h"
#include "../m17_rx.h"
#include "../m17_tx.h"

static double noise_rms; static int invert, one_stage, busy, m17ch;
static uint32_t nseed = 777;
static double gauss(void)
{
    double u1, u2;
    nseed = nseed * 1664525u + 1013904223u; u1 = ((nseed >> 8) + 1.0) / 16777217.0;
    nseed = nseed * 1664525u + 1013904223u; u2 = (nseed >> 8) / 16777216.0;
    return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}
static dmr_rx_t fe; static m17_rx_t mr;
static uint8_t keep[300];
static int rx_on = 1;
static void rx_block(int16_t *b)
{
    for (int i = 0; i < 24; i++) {
        double v = b[i] * (invert ? -1.0 : 1.0) + noise_rms * gauss();
        b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (!rx_on) return;
    dmr_rx_process(&fe, b, 24); m17_rx_block(&mr);
    if (busy) {
        static int hold;
        nseed = nseed * 1664525u + 1013904223u;
        if (hold) { hold--; return; }
        if ((nseed >> 16) % 10 == 0) { hold = 1; return; }
    }
    if (one_stage) m17_rx_service(&mr);
    else while (m17_rx_service(&mr));
}

static int npkt, pkt_kept, pkt_len, nvoice, ncall[5], ntext;
static uint8_t pkt_got[300];
static char text_got[64], src_got[12];
static void pcb(void *c, const uint8_t *d, int kept, int len)
{
    (void)c;
    npkt++; pkt_kept = kept; pkt_len = len;
    memcpy(pkt_got, d, kept);
}
static void vcb(void *c, const uint8_t c2[8]) { (void)c; (void)c2; nvoice++; }
static void ccb(void *c, int k, const char *s, const char *d, uint16_t type)
{
    (void)c; (void)d; (void)type;
    if (k >= 0 && k < 5) ncall[k]++;
    if (k != 2) strcpy(src_got, s);
    if (k == 4) { ntext++; strcpy(text_got, mr.text); }
}
static void vsrc(void *c, uint8_t c2[8]) { (void)c; for (int i = 0; i < 8; i++) c2[i] = (uint8_t)(i * 29 + 3); }

/* -ppm: the sender's clock is that much faster than ours: its samples read at other places (straight lines between them) */
static double ppm, rs_pos;
static int16_t rs_prev, rs_out[24];
static int rs_n;
static void feed(const int16_t *b)
{
    if (ppm == 0) { int16_t c[24]; memcpy(c, b, sizeof c); rx_block(c); return; }
    for (int i = 0; i < 24; i++) {
        while (rs_pos < 1.0) {
            rs_out[rs_n++] = (int16_t)(rs_prev + (b[i] - rs_prev) * rs_pos);
            if (rs_n == 24) { rx_block(rs_out); rs_n = 0; }
            rs_pos += 1.0 + ppm * 1e-6;
        }
        rs_pos -= 1.0; rs_prev = b[i];
    }
}
static m17_tx_t tx;
static void gap(int blocks) { int16_t b[24]; for (int i = 0; i < blocks; i++) { memset(b, 0, sizeof b); rx_block(b); } }
/* one transmission; hit: this packet frame (from 0) is noise, -1 none; stop_at: voice frames, 0 = a packet */
static void air(int hit, int stop_at)
{
    int16_t b[24];
    int guard = 0;
    m17_tx_start(&tx);
    for (;;) {
        if (stop_at && tx.phase == M17_TX_STREAM && tx.fn >= stop_at) m17_tx_stop(&tx);
        m17_tx_render(&tx, b, 24);
        if (hit >= 0 && tx.phase != M17_TX_LSF && (int)tx.n_frames == 3 + hit && tx.si >= 20)   /* preamble, LSF, frames; its sync word stays */
            for (int i = 0; i < 24; i++) b[i] = (int16_t)(6000 * gauss());
        feed(b);
        if (tx.phase == M17_TX_DONE && !tx.live) break;
        if (++guard > 400000) { printf("FAIL: never finished\n"); exit(1); }
    }
}
static void lsf(const char *src, const char *dst, int type)
{
    memset(&tx, 0, sizeof tx);
    m17_call_encode(src, tx.lsf.src); m17_call_encode(dst, tx.lsf.dst);
    tx.lsf.type[0] = (uint8_t)(type >> 8); tx.lsf.type[1] = (uint8_t)type;
    tx.n_pre = 1; tx.amp = 8000.0f; tx.voice = vsrc;
}

int main(int argc, char **argv)
{
    static const int lens[] = { 1, 5, 21, 22, 46, 47, 67, 96, 97, 160, 245, 296, 297, 500, 821 };
    static char text[900];
    static uint8_t pkt[M17_PKT_MAX];
    int fails = 0, ok = 0, sent = 0, ai;
    for (ai = 1; ai < argc; ai++) {
        if (!strcmp(argv[ai], "-n") && ai + 1 < argc) noise_rms = atof(argv[++ai]);
        else if (!strcmp(argv[ai], "-seed") && ai + 1 < argc) nseed = (uint32_t)atoi(argv[++ai]);
        else if (!strcmp(argv[ai], "-ppm") && ai + 1 < argc) ppm = atof(argv[++ai]);
        else if (!strcmp(argv[ai], "-i")) invert = 1;
        else if (!strcmp(argv[ai], "-m17ch")) m17ch = 1;
        else if (!strcmp(argv[ai], "-1")) one_stage = 1;
        else if (!strcmp(argv[ai], "-busy")) one_stage = busy = 1;
        else { fprintf(stderr, "usage: m17_pkt_test [-n noise] [-i] [-m17ch] [-1] [-busy] [-seed n] [-ppm n]\n"); return 2; }
    }
    dmr_rx_init(&fe, 0, 0, 0); fe.dmr_off = 0;
    m17_rx_init(&mr, &fe, vcb, ccb, 0);
    dmr_rx_filter(&fe, m17ch);
    mr.pkt_buf = keep; mr.pkt_max = sizeof keep; mr.pkt_cb = pcb;
    gap(400);

    /* texts of all those lengths, CAN 0 and CAN 9, one after the other with 100 ms between them */
    for (unsigned li = 0; li < sizeof lens / sizeof lens[0]; li++) {
        int n = lens[li], plen, want;
        for (int i = 0; i < n; i++) text[i] = (char)(' ' + (i * 7 + n) % 95);
        plen = m17_packet_sms(text, n, pkt, sizeof pkt);
        lsf("N0CALL", li & 1 ? "DB0WIZ" : "@ALL", li & 1 ? 0x0480 : 0x0000);
        tx.mode = M17_TX_MODE_PACKET; tx.pkt = pkt; tx.pkt_len = plen;
        npkt = 0; src_got[0] = 0;
        air(-1, 0); gap(200);
        sent++;
        want = plen - 2 < (int)sizeof keep ? plen - 2 : (int)sizeof keep;
        if (npkt == 1 && pkt_len == plen - 2 && pkt_kept == want && !memcmp(pkt_got, pkt, want) && !strcmp(src_got, "N0CALL")) ok++;
        else if (npkt) { printf("FAIL: text of %d: %d deliveries, %d of %d bytes, from '%s'\n", n, npkt, pkt_kept, pkt_len, src_got); fails++; }
        else if (noise_rms == 0) { printf("FAIL: text of %d not received\n", n); fails++; }
    }
    printf("texts as packets: %d of %d received (LSF ok %u bad %u, packets ok %u bad %u, voice frames %d)\n", ok, sent,
           mr.n_lsf_ok, mr.n_lsf_bad, mr.n_pkt_ok, mr.n_pkt_bad, nvoice);
    if (nvoice) { printf("FAIL: a packet played as voice\n"); fails++; }

    if (noise_rms == 0) {
        /* a frame destroyed: nothing delivered, whichever frame; and the same packet right after it comes through */
        for (int hit = 0; hit < 4; hit++) {
            for (int i = 0; i < 80; i++) text[i] = (char)('A' + i % 26);
            lsf("N0CALL", "DB0WIZ", 0x0000);
            tx.mode = M17_TX_MODE_PACKET; tx.pkt = pkt; tx.pkt_len = m17_packet_sms(text, 80, pkt, sizeof pkt);
            npkt = 0;
            air(hit, 0); gap(100);
            if (npkt) { printf("FAIL: a packet with frame %d destroyed was delivered\n", hit); fails++; }
            air(-1, 0); gap(100);
            if (npkt != 1 || memcmp(pkt_got, pkt, 82)) { printf("FAIL: the packet after a destroyed one (frame %d): %d\n", hit, npkt); fails++; }
        }
        printf("destroyed frames: packets bad %u\n", mr.n_pkt_bad);

        /* another type than a text: as it is. And one frame of 25 bytes exactly (22 + type + CRC) is covered above */
        {
            static uint8_t raw[60];
            uint16_t c;
            raw[0] = 0x00; for (int i = 1; i < 58; i++) raw[i] = (uint8_t)(i * 5);
            c = m17_crc(raw, 58); raw[58] = (uint8_t)(c >> 8); raw[59] = (uint8_t)c;
            lsf("N0CALL", "DB0WIZ", 0x0000);
            tx.mode = M17_TX_MODE_PACKET; tx.pkt = raw; tx.pkt_len = 60;
            npkt = 0; air(-1, 0); gap(100);
            if (npkt != 1 || pkt_len != 58 || memcmp(pkt_got, raw, 58)) { printf("FAIL: raw packet: %d deliveries, %d bytes, packets bad %u, LSF ok %u bad %u, sync %u, fly %u, bad %u, in_call %d pkt %d n %d\n", npkt, pkt_len, mr.n_pkt_bad, mr.n_lsf_ok, mr.n_lsf_bad, mr.n_sync, mr.n_fly, mr.n_bad, mr.in_call, mr.pkt, mr.pkt_n); fails++; }
            raw[59] ^= 1;                                        /* a wrong CRC */
            npkt = 0; air(-1, 0); gap(100);
            if (npkt) { printf("FAIL: a packet with a wrong CRC was delivered\n"); fails++; }
        }

        /* a voice call 60 ms after a packet: its LSF is taken and it plays */
        lsf("N0CALL", "DB0WIZ", 0x0000);
        tx.mode = M17_TX_MODE_PACKET; tx.pkt = pkt; tx.pkt_len = m17_packet_sms("hello", 5, pkt, sizeof pkt);
        npkt = 0; air(-1, 0); gap(120);
        lsf("N1CALL", "@ALL", M17_TYPE_VOICE_3200);
        nvoice = 0; air(-1, 50); gap(600);
        if (npkt != 1 || nvoice < 98 || strcmp(src_got, "N1CALL")) { printf("FAIL: voice after a packet: %d packets, %d voice frames, '%s'\n", npkt, nvoice, src_got); fails++; }
        else printf("voice call after a packet: %d voice frames\n", nvoice);

        /* a voice call whose LSF says "packet" and stream frames follow (a faulty sender): no voice, no packet, and the
           receiver is free again afterwards */
        lsf("N2CALL", "@ALL", 0x0000);
        npkt = 0; nvoice = 0; air(-1, 30); gap(600);
        if (npkt || nvoice) { printf("FAIL: stream frames behind a packet LSF: %d packets, %d voice frames\n", npkt, nvoice); fails++; }
        lsf("N1CALL", "@ALL", M17_TYPE_VOICE_3200);
        nvoice = 0; air(-1, 30); gap(600);
        if (nvoice < 58) { printf("FAIL: voice after that: %d\n", nvoice); fails++; }
    }

    /* the call's text: 1 to 4 blocks, in the LSF and then one block per superframe in turn; a receiver that comes a second
       late gets it as well; it is told once */
    for (int nb = 1; nb <= 4; nb++) for (int late = 0; late < 2; late++) {
        static const char *full = "Dennis, JO42 near Hannover, TH-D74 with Kenwouldn't  ";      /* 52 */
        char want[64];
        int16_t b[24];
        int len = nb * 13 - (nb == 4 ? 2 : 5), blocks = 0, guard = 0;   /* the last block not full: spaces fill it */
        memcpy(want, full, len); want[len] = 0;
        while (len > 0 && want[len - 1] == ' ') want[--len] = 0;
        lsf("N0CALL", "@ALL", M17_TYPE_VOICE_3200);
        ntext = 0; text_got[0] = 0; nvoice = 0;
        m17_tx_start(&tx);
        for (;;) {
            if (tx.phase == M17_TX_PRE || (tx.phase == M17_TX_STREAM && tx.si >= M17_SYMS && tx.fn % 6 == 0)) {
                int k = tx.phase == M17_TX_PRE ? 0 : (tx.fn / 6) % nb;
                memset(tx.lsf.meta, ' ', 14);
                tx.lsf.meta[0] = (uint8_t)(((1 << nb) - 1) << 4 | 1 << k);
                for (int i = 0; i < 13 && 13 * k + i < (int)strlen(want); i++) tx.lsf.meta[1 + i] = (uint8_t)want[13 * k + i];
                m17_lsf_set_crc(&tx.lsf);
            }
            if (tx.phase == M17_TX_STREAM && tx.fn >= 150) m17_tx_stop(&tx);
            m17_tx_render(&tx, b, 24);
            rx_on = !late || blocks >= 2000;
            rx_block(b);
            blocks++;
            if (tx.phase == M17_TX_DONE && !tx.live) break;
            if (++guard > 400000) { printf("FAIL: never finished\n"); return 1; }
        }
        rx_on = 1; gap(600);
        if (ntext == 1 && !strcmp(text_got, want)) ;
        else if (ntext > 1 || (ntext && strcmp(text_got, want)) || noise_rms == 0) {
            printf("FAIL: text of %d blocks%s: told %d times, '%s'\n", nb, late ? " (late)" : "", ntext, text_got); fails++;
        }
        if (noise_rms == 0 && nvoice < (late ? 180 : 298)) { printf("FAIL: voice with text: %d\n", nvoice); fails++; }
    }
    printf("text in the call: last one '%s'\n", text_got);
    printf(fails ? "FAILED\n" : "PASS\n");
    return fails != 0;
}
