/* Host test for the error correction of the DMR link control (src/dmr_rx.c): LCs coded by dmr_tx, bit errors put in,
 * decoded by the receiver's own functions.
 *   1. header: any one to three bit errors are corrected; embedded LC: any one, and one in each row
 *   2. random errors at 1 to 12 %: the share that comes through; wrong LCs (about one in a million is expected)
 *   3. embedded LC put together from two calls' fragments (a lost burst): hardly ever a third LC
 *   ./dmr_lc_test */
#include <stdio.h>
#include <string.h>
#include "../dmr_rx.c"
#include "../dmr_tx.h"

static uint32_t seed = 99;
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
static dmr_rx_t rx;
static struct { int n, flco; uint32_t dst, src; } got;
static void on_lc(void *c, int dt, int flco, int fid, uint32_t dst, uint32_t src) { (void)c; (void)dt; (void)fid; got.n++; got.flco = flco; got.dst = dst; got.src = src; }
static void voice(void *c, char d[49]) { (void)c; memset(d, 0, 49); }

typedef struct { uint32_t dst, src; int flco; uint8_t hdr[216], emb[128]; } call_t;
static void make(call_t *c, uint32_t dst, uint32_t src, int flco)
{
    static dmr_tx_t t;
    uint8_t b[33];
    int i;
    memset(&t, 0, sizeof t);
    t.dst = c->dst = dst; t.src = c->src = src; t.flco = c->flco = flco; t.cc = 1; t.dup = 1; t.n_hdr = 3; t.n_term = 2; t.voice = voice;
    dmr_tx_start(&t);
    while (dmr_tx_next_burst(&t, b) != DMR_TX_HDR) ;
    for (i = 0; i < 216; i++) { int k = i < 108 ? i : i + 48; c->hdr[i] = b[k >> 3] >> (7 - (k & 7)) & 1; }
    memcpy(c->emb, t.emb, 128);
}
/* 1 = this call's LC, 0 = none, -1 = another one */
static int res(const call_t *c) { return !got.n ? 0 : got.dst == c->dst && got.src == c->src && got.flco == c->flco ? 1 : -1; }
static int hdr(const call_t *c, const uint8_t *b) { got.n = 0; lc_load(&rx, b, 1); lc_run(&rx); return res(c); }
static int emb(const call_t *c, const uint8_t *e) { got.n = 0; memcpy(rx.emb[0], e, 128); emb_lc(&rx, 0, 0); return res(c); }

int main(void)
{
    static const int pm[] = { 10, 25, 50, 80, 120 };          /* bit error rate, 1/1000 */
    call_t c, d;
    uint8_t b[216], e[128];
    int i, j, k, n, bad = 0, wrong = 0, mixed = 0;
    dmr_rx_init(&rx, 0, 0, 0); rx.lc_cb = on_lc; lc_tables();
    make(&c, 9990, 1234567, 3);
    if (hdr(&c, c.hdr) != 1 || emb(&c, c.emb) != 1) { printf("FAIL: without errors\n"); return 1; }
    for (i = 0; i < 216; i++) for (j = i; j < 216; j++) {
        if ((i >= 98 && i < 118) || (j >= 98 && j < 118)) continue;            /* slot type */
        memcpy(b, c.hdr, 216); b[i] ^= 1; if (j != i) b[j] ^= 1;
        if (hdr(&c, b) != 1) bad++;
        for (k = j + 1; k < 216 && j != i; k++) if (k < 98 || k >= 118) { b[k] ^= 1; if (hdr(&c, b) != 1) bad++; b[k] ^= 1; }
    }
    printf("header: %d of the patterns with 1 to 3 errors lost\n", bad);
    /* errors in the parity bits alone cost nothing: the RS check comes first */
    /* the parity row has no correction of its own: its 16 bits are every 8th one received */
    for (i = 0, n = 0; i < 128; i++) { memcpy(e, c.emb, 128); e[i] ^= 1; if ((i & 7) != 7 && emb(&c, e) != 1) n++; }
    for (k = 0; k < 2000; k++) {
        memcpy(e, c.emb, 128);
        for (i = 0; i < 7; i++) e[i + 8 * (rnd() % 16)] ^= 1;
        if (emb(&c, e) != 1) n++;
    }
    printf("embedded: %d of the patterns with 1 error a row lost\n", n);
    bad += n;
    for (k = 0; k < (int)(sizeof pm / sizeof pm[0]); k++) {
        int nh = 0, ne = 0;
        for (n = 0; n < 20000; n++) {
            if (n % 100 == 0) make(&c, 1 + rnd() % 16777214, 1 + rnd() % 16777214, n & 4 ? 3 : 0);
            memcpy(b, c.hdr, 216); memcpy(e, c.emb, 128);
            for (i = 0; i < 216; i++) b[i] ^= rnd() % 1000 < (uint32_t)pm[k];
            for (i = 0; i < 128; i++) e[i] ^= rnd() % 1000 < (uint32_t)pm[k];
            i = hdr(&c, b); nh += i == 1; wrong += i < 0;
            i = emb(&c, e); ne += i == 1; wrong += i < 0;
        }
        printf("BER %4.1f %%: header %5.1f %%, embedded %5.1f %%\n", pm[k] / 10.0, nh / 200.0, ne / 200.0);
    }
    printf("wrong LCs: %d of 200000\n", wrong);
    for (n = 0; n < 200000; n++) {
        if (n % 20 == 0) { make(&c, 1 + rnd() % 16777214, 1 + rnd() % 16777214, 0); make(&d, n % 40 ? c.dst : 1 + rnd() % 16777214, 1 + rnd() % 16777214, 0); }
        k = 1 + rnd() % 14;
        for (i = 0; i < 128; i++) e[i] = (k >> (i / 32) & 1 ? c.emb : d.emb)[i] ^ (rnd() % 1000 < 25);
        if (emb(&c, e) < 0 && res(&d) < 0) mixed++;
    }
    printf("two calls mixed: %d of 200000 gave a third LC\n", mixed);
    i = bad || wrong > 2 || mixed > 20;
    printf(i ? "FAILED\n" : "PASS\n");
    return i;
}
