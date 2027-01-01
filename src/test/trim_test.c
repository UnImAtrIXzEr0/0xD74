/* trim.c: menu 996 Frequency Trim. ./trim_test -> PASS */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define TRIM_HOST_TEST
static uint8_t nv[4];
static uint32_t ref_v, ref_p;
static uint16_t adj = 0xFFFF;
static uint32_t nv_word(void) { uint32_t w; memcpy(&w, nv, 4); return w; }
#define SET_WORD(a) nv_word()
#define ADJ_ITEM adj
#define REF_SET(v, p) (ref_v = (v), ref_p = (p))
static uint32_t TXCFG[16] = { 0x54524D44u, 2 }, sent;
static uint8_t DISP_SEL, bcls[2] = { 3, 3 };
#define TXCFG_MAGIC 0x54524D44u
#define SET_RD(a, n, p) memcpy(p, nv, n)
#define SET_WR(a, n, p) memcpy(nv, p, n)
#define TX_SET(hz, b) (sent = (hz))
#define BAND_CLASS(b) bcls[b]
#define LAMP_REQUEST(a, b) ((void)0)
#define TX_OFF() ((void)0)
static uint32_t rx_hzs[3] = { 0, 435000000u, 435000000u };  /* the bands (1 A, 2 B) receive here */
#define rx_hz rx_hzs[1]
#define RX_HZ(b) rx_hzs[b]
void publish_chan(void) {}
#include "../arm/trim.c"
uint8_t rf_inhibit, rf_blocked;
void mmdvm_tx_off(void) {}
void mmdvm_term_update(uint32_t s) { (void)s; }
uint32_t term_setting(void) { return 0; }
void arm_trail(uint32_t c, uint32_t a, uint32_t b) { (void)c; (void)a; (void)b; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int tx(void) { const uint32_t f = 433650000u; tx_freq(f, 0); tx_off(); return (int)(sent - f); }
static void raw(int sel, int nsel, int w) { nv[0] = (uint8_t)sel; nv[1] = (uint8_t)nsel; nv[2] = (uint8_t)w; nv[3] = (uint8_t)(w >> 8); }
static int ref(uint32_t v) { ref_tune(v, 0xFF); return ref_p == 0xFF ? (int)ref_v : -1; }
#define MARK 0x4652
int main(void)
{
    uint32_t v;
    raw(0xFF, 0xFF, 0xFFFF); CHECK(trim_get() == 20 && ref(1962) == 1962, "erased: %d", ref(1962));
    raw(0, 0, 0); CHECK(ref(1962) == 1962, "zeros: %d", ref(1962));
    raw(25, 0xFF ^ 25, 0x7FFF); CHECK(trim_get() == 20 && ref(1962) == 1962, "V2.15's +200 Hz counts as steps: %d", ref(1962));
    raw(0xC0 | 25, 0x3F ^ 25, -179); CHECK(trim_get() == 20 && ref(1962) == 1962, "V2.07's +200 Hz: %d", ref(1962));
    { trim_set_t t; trim_read(&t); trim_write(&t); }       /* as menu 997 does */
    CHECK(trim_get() == 20 && ref(1962) == 1962 && nv[0] == 0xC0, "menu 997 turns old Hz into steps: %02x", nv[0]);
    raw(26, 0xFF ^ 27, MARK); CHECK(ref(1962) == 1962, "bad check byte: %d", ref(1962));
    raw(42, 0xFF ^ 42, MARK); CHECK(ref(1962) == 1962, "option out of range: %d", ref(1962));
    raw(0xC0, 0x3F, 0);                                    /* 997 MMDVM Hotspot in the same byte stays */
    for (v = 0; v < 41; v++) {
        trim_set(v);
        CHECK(trim_get() == v && ref(1962) == 1942 + (int)v && ref_used == ref_v && (nv[0] & 0xC0) == 0xC0 && nv[1] == (uint8_t)~nv[0], "option %u: %d", v, ref(1962));
        CHECK(tx() == 0, "TX frequency shifted too: %d", tx());
    }
    CHECK(ref(4090) == 4095 && ref(4095) == 4095, "above 12 bits: %d", ref(4090));
    trim_set(0); CHECK(ref(5) == 0 && ref(20) == 0 && ref(21) == 1, "below 0: %d", ref(5));
    for (adj = 0; adj < 6; adj++) CHECK(ref(1962) == (adj >= 1 && adj <= 3 ? 1962 : 1942), "alignment item %u: %d", adj, ref(1962));
    adj = 0xFFFF;
    trim_set(99); CHECK(ref(1962) == 1962, "bad option");
    { char o[32];
      static const struct { int n; const char *s; } T[] = { { -20, "-20" }, { -9, "-9" }, { 0, "0" }, { 1, "+1" }, { 10, "+10" }, { 20, "+20" } };
      for (v = 0; v < 6; v++) { *put_steps(o, T[v].n) = 0; CHECK(!strcmp(o, T[v].s), "text %s, not %s", o, T[v].s); } }
    /* TXCFG bit 31: no DMR walk on a channel that sends where it receives */
    rx_hz = 433650000u; TXCFG[1] = 1; tx(); CHECK(TXCFG[1] == (1u | 1u << 31), "simplex channel: %08x", TXCFG[1]);
    rx_hz = 441250000u; tx(); CHECK(TXCFG[1] == 1, "repeater channel: %08x", TXCFG[1]);
    DISP_SEL = 1; rx_hzs[2] = 433650000u; tx(); CHECK(TXCFG[1] == (1u | 1u << 31), "band B simplex: %08x", TXCFG[1]);
    DISP_SEL = 0; tx(); CHECK(TXCFG[1] == 1, "back on band A, repeater: %08x", TXCFG[1]);
    rx_hz = 433650000u;
    tx(); rf_inhibit = 1; tx(); CHECK(TXCFG[1] == 1, "terminal mode: %08x", TXCFG[1]);
    puts(fails ? "FAILED" : "PASS");
    return fails != 0;
}
