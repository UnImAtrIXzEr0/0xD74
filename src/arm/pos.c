/*
 * Own position in our YSF (DN), M17 and DMR calls, menu 654 "Position TX" (default Off).
 *
 * Source: as the stock D-STAR "GPS Info. in Frame" (c00edcf4): menu 401 My Position picks the live $GPRMC sentence
 * (c00462a0; only with 400 Built-in GPS on and a valid fix) or one made from a stored position (c0046354). The digits
 * menu 402 Position Ambiguity hides are zeroed.
 *
 * At each key-up the UI task publishes the ready-made fields for the DSP (hook.c POS_ADDR):
 *   YSF: the 20 bytes of DT1 + DT2 (V/D mode 2 DCH, FN 6 and 7): a Yaesu radio's short position record, Mic-E coded;
 *   M17: the META field with a GNSS record (M17 specification 2.0);
 *   DMR: a data packet the DSP sends right after the call, on the same key-up (hook.c DD_ADDR): a Motorola LRRP report to
 *        BrandMeister's APRS gateway <country code>999 or the ID set in 655, at most every DD_MIN_S.
 *        Also without a call, with the [BCN] key or every so many minutes (pager_tx.c bcn_tick asks for the packet and sends it).
 * No position (switch off, no fix): the block says so, and nothing is sent.
 */
#include <stdint.h>
#include "pos.h"
#include "dmr_data.h"

/* ---- NMEA $GPRMC -> latitude / longitude in 1/10000 minutes (host test: src/test/pos_test.c) ---- */
static int digits(const char *s, int n, uint32_t *v)
{
    int i;
    for (*v = 0, i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        *v = *v * 10u + (uint32_t)(s[i] - '0');
    }
    return 1;
}
/* [d]ddmm.ffff with nd degree digits; hide = 402's digits, from the 1/100 minute up */
static int angle(const char *s, int nd, int hide, int32_t *out)
{
    static const uint32_t step[5] = { 100u, 1000u, 10000u, 100000u, 600000u };
    uint32_t deg, min, f = 0, w = 1000u, m;
    if (!digits(s, nd, &deg) || !digits(s + nd, 2, &min) || min > 59u) return 0;
    s += nd + 2;
    if (*s == '.') for (s++; *s >= '0' && *s <= '9' && w; s++, w /= 10u) f += (uint32_t)(*s - '0') * w;
    m = min * 10000u + f;
    m -= m % step[hide < 0 || hide > 4 ? 0 : hide];
    *out = (int32_t)(deg * 600000u + m);
    return 1;
}
int pos_parse_rmc(const char *s, int hide, int32_t *lat, int32_t *lon)
{
    const char *f[7];
    int n = 0, i;
    for (i = 0; i < 100 && s[i] && s[i] != '*' && n < 7; i++) if (s[i] == ',') f[n++] = s + i + 1;
    /* f[0] time, f[1] status, f[2] latitude, f[3] N/S, f[4] longitude, f[5] E/W */
    if (n < 6 || s[0] != '$' || s[3] != 'R' || s[4] != 'M' || s[5] != 'C' || f[1][0] != 'A') return 0;
    if (!angle(f[2], 2, hide, lat) || !angle(f[4], 3, hide, lon) || *lat > POS_LAT_MAX || *lon > POS_LON_MAX) return 0;
    if (f[3][0] == 'S') *lat = -*lat; else if (f[3][0] != 'N') return 0;
    if (f[5][0] == 'W') *lon = -*lon; else if (f[5][0] != 'E') return 0;
    return 1;
}

/* a Yaesu radio's short record (22 62): Mic-E latitude digits with the N/S, longitude offset and E/W flags, longitude,
   speed and course 0, end mark 03 and the sum of everything before it */
void pos_ysf(int32_t lat, int32_t lon, uint8_t o[20])
{
    uint32_t a = (uint32_t)(lat < 0 ? -lat : lat) / 100u, b = (uint32_t)(lon < 0 ? -lon : lon) / 100u;    /* 1/100 min */
    uint32_t ad = a / 6000u, am = a % 6000u, bd = b / 6000u, bm = b % 6000u, sum = 0;
    int off = bd < 10u || bd >= 100u, i;
    if (ad > 89u) { ad = 89u; am = 5999u; }
    if (bd > 179u) { bd = 179u; bm = 5999u; }
    o[0] = 0x1B; o[1] = 0x22; o[2] = 0x62; o[3] = 0x5F; o[4] = 0x27;
    o[5] = (uint8_t)(0x50u | ad / 10u);
    o[6] = (uint8_t)(0x30u | ad % 10u);
    o[7] = (uint8_t)(0x50u | am / 1000u);
    o[8] = (uint8_t)((lat < 0 ? 0x30u : 0x50u) | am / 100u % 10u);
    o[9] = (uint8_t)((off ? 0x50u : 0x30u) | am / 10u % 10u);
    o[10] = (uint8_t)((lon < 0 ? 0x50u : 0x30u) | am % 10u);
    o[11] = (uint8_t)(bd < 10u ? 0x76u + bd : bd < 100u ? 0x26u + bd - 10u : bd < 110u ? 0x6Cu + bd - 100u : 0x26u + bd - 110u);
    o[12] = (uint8_t)(bm / 100u < 10u ? 0x58u + bm / 100u : 0x26u + bm / 100u - 10u);
    o[13] = (uint8_t)(0x1Cu + bm % 100u);
    o[14] = 0x6C; o[15] = 0x20; o[16] = 0x1C; o[17] = 0x20; o[18] = 0x03;
    for (i = 0; i < 19; i++) sum += o[i];
    o[19] = (uint8_t)sum;
}

/* 24-bit signed fraction of max (1/10000 min), rounded: |v| * (2^23 - 1) / max by long division (no 64 bits) */
static uint32_t frac24(int32_t v, uint32_t max)
{
    uint32_t a = (uint32_t)(v < 0 ? -v : v), q = 0, r = a, i;
    if (a >= max) q = 0x7FFFFFu;
    else {
        for (i = 0; i < 23; i++) { r <<= 1; q <<= 1; if (r >= max) { r -= max; q |= 1u; } }    /* a * 2^23 / max */
        if (r >= max - r && q < 0x7FFFFFu) q++;
    }
    return (v < 0 ? 0u - q : q) & 0xFFFFFFu;
}
void pos_m17(int32_t lat, int32_t lon, uint8_t o[14])
{
    uint32_t a = frac24(lat, POS_LAT_MAX), b = frac24(lon, POS_LON_MAX);
    int i;
    for (i = 0; i < 14; i++) o[i] = 0;
    o[0] = 0xF2;                                /* source: other; station: handheld */
    o[1] = 0x80;                                /* the position is valid, nothing else is */
    o[3] = (uint8_t)(a >> 16); o[4] = (uint8_t)(a >> 8); o[5] = (uint8_t)a;
    o[6] = (uint8_t)(b >> 16); o[7] = (uint8_t)(b >> 8); o[8] = (uint8_t)b;
}

#ifndef POS_HOST_TEST
#define SET_RD   ((int (*)(uint32_t, uint32_t, void *))0xc0010825u)        /* addr, len, dst */
#define RMC_LIVE ((int (*)(int, char *, int))0xc00462a1u)                  /* sentence (4 = RMC), dst, size -> length */
#define RMC_MEM  ((int (*)(int, int, char *, int))0xc0046355u)             /* My Position 0..4, sentence, dst, size */
uint32_t pos_get(void);                         /* menu.c: 654 */
uint32_t aprs_id(void);                         /* menu.c: 655, 0 = Auto */

static uint8_t set8(uint32_t addr) { uint8_t v = 0; SET_RD(addr, 1, &v); return v; }

/* ---- DMR: the packet for the DSP (hook.c DD_ADDR), uncached here ---- */
#define DD         ((volatile uint32_t *)0x80001E40u)   /* magic, seq | bursts << 8, dst, src, 8 bursts of 12 bytes, sum */
#define DD_ST      (*(volatile uint32_t *)0x80001EC0u)  /* the DSP's: magic ^ seq once that packet has gone out */
#define DD_MAGIC   0x54414444u                          /* "DDAT" */
#define DD_BURSTS  8
#define DD_MIN_S   300u
#define TXCFG      ((volatile uint32_t *)0x80001F80u)   /* ui.c publish_txcfg: magic, mode (kind in bits 0-7, 1 = DMR), dst, src */
#define TXCFG_MAGIC 0x54524D44u
#define TIME_GET   ((void (*)(uint8_t *, int))0xc001a89fu)                  /* YY MM DD hh mm ss; 1 = read the RTC */

/* the packet of an interval report, asked for by the DSP-control task (pager_tx.c), made here in the UI task */
volatile uint8_t bcn_st;                        /* 0 nothing, 1 asked for, 2 ready, 3 no position */
uint8_t bcn_pkt[DD_BURSTS * DD_BLOCK];
int bcn_n;
uint32_t bcn_dst, bcn_ms, bcn_sent_dst;         /* the last one that went out: DSP clock, 0 = none yet */
#define DSP_MS (*(volatile uint32_t *)0x80001EC4u)
static uint32_t ip_id;
static void bcn_make(int32_t lat, int32_t lon)
{
    uint8_t l[DD_LRRP_LEN];
    uint32_t src = TXCFG[3];
    int i;
    bcn_dst = aprs_id();
    if (!bcn_dst) bcn_dst = dd_aprs_id(src);
    for (i = 0; i < DD_BURSTS * DD_BLOCK; i++) bcn_pkt[i] = 0;
    bcn_n = TXCFG[0] == TXCFG_MAGIC && (TXCFG[1] & 0xFFu) == 1u && bcn_dst ? dd_udp(bcn_dst, src, DD_LRRP_PORT, ++ip_id, l, dd_lrrp(lat, lon, l), bcn_pkt, DD_BURSTS) : 0;
    __asm__ volatile("" ::: "memory");
    bcn_st = bcn_n ? 2 : 3;
}

static void dd_publish(int32_t lat, int32_t lon)
{
    static uint32_t seq, t_job, t_sent, last_dst;
    static uint8_t have;
    static union { uint32_t w[DD_BURSTS * 3]; uint8_t b[DD_BURSTS * DD_BLOCK]; } p;
    uint8_t l[DD_LRRP_LEN], t[6];
    uint32_t src = TXCFG[3], dst = aprs_id(), now, sum = 0, h[4];
    int n, i;
    if (!dst) dst = dd_aprs_id(src);
    if (TXCFG[0] != TXCFG_MAGIC || (TXCFG[1] & 0xFFu) != 1u || !dst) return;
    TIME_GET(t, 1);
    now = t[2] * 86400u + t[3] * 3600u + t[4] * 60u + t[5];               /* a new month looks like a long time: sends */
    if (seq && DD_ST == (DD_MAGIC ^ seq)) { t_sent = t_job; have = 1; }   /* the last one went out */
    if (dst != last_dst) have = 0;              /* another gateway: does not wait */
    if (have && now - t_sent < DD_MIN_S) return;
    if (bcn_ms && dst == bcn_sent_dst && DSP_MS - bcn_ms < DD_MIN_S * 1000u) return;     /* an interval report just went out */
    for (i = 0; i < DD_BURSTS * 3; i++) p.w[i] = 0;
    n = dd_lrrp(lat, lon, l);
    n = dd_udp(dst, src, DD_LRRP_PORT, ++ip_id, l, n, p.b, DD_BURSTS);
    if (!n) return;
    seq = seq >= 255u ? 1u : seq + 1u;
    t_job = now;
    last_dst = dst;
    h[0] = DD_MAGIC; h[1] = seq | (uint32_t)n << 8; h[2] = dst; h[3] = src;
    for (i = 0; i < 4; i++) sum += h[i];
    for (i = 1; i < 4; i++) DD[i] = h[i];
    for (i = 0; i < DD_BURSTS * 3; i++) { DD[4 + i] = p.w[i]; sum += p.w[i]; }
    DD[4 + DD_BURSTS * 3] = sum;
    DD[0] = DD_MAGIC;                           /* last, as below */
}

static volatile uint8_t pos_req;
/* our own position for the display (ui.c: how far away the M17 station heard is): asked from any task, read here in the
   UI task with the next pass, and ui.c is told (m17_pos_own) */
static volatile uint8_t own_req;
void m17_pos_own(int ok, int32_t lat, int32_t lon);             /* ui.c */
void ui_wake_dsp(void);                         /* pghot.c: wake the UI task (its own message pool) */
void pos_own_ask(void) { own_req = 1; ui_wake_dsp(); }

/* radio task, at every TX request (mmdvm.c term_tx_prep), before the DSP starts: the last call's position goes, a new one
   is asked for. The DSP looks for it until its first frame with a position (YSF 400 ms, M17 250 ms), so a call never
   carries an old one */
void pos_keyup(void)
{
    POSB[0] = 0;
    DD[0] = 0;
    if (!pos_get()) return;
    pos_req = 1;
    ui_wake_dsp();
}

/* UI task, top of its loop (pghot.c ui_loop_tick): not deeper, the stock sentence builders need stack */
void pos_tick(void)
{
    static char s[104];
    union { uint32_t w[9]; uint8_t b[36]; } p;
    int32_t lat, lon;
    uint32_t src, sum = 0;
    int i, n = 0, call = pos_req, bcn = bcn_st == 1, own = own_req;
    if (!call && !bcn && !own) return;
    pos_req = 0; own_req = 0;
    for (i = 0; i < 104; i++) s[i] = 0;
    src = set8(0x11C0u);                        /* 401: 0..4 stored, else GPS */
    if (src < 5u) n = RMC_MEM((int)src, 4, s, 100);
    else if (set8(0x1100u) == 1u) n = RMC_LIVE(4, s, 100);                  /* 400 Built-in GPS */
    if (n < 20 || n > 100 || !pos_parse_rmc(s, set8(0x1101u), &lat, &lon) || (!lat && !lon)) {      /* 0, 0: a My Position never filled in */
        if (bcn) bcn_st = 3;
        if (own) m17_pos_own(0, 0, 0);
        return;
    }
    if (own) m17_pos_own(1, lat, lon);
    if (bcn) bcn_make(lat, lon);
    if (!call) return;
    p.w[8] = 0;
    pos_ysf(lat, lon, p.b);
    pos_m17(lat, lon, p.b + 20);
    for (i = 0; i < 9; i++) { POSB[1 + i] = p.w[i]; sum += p.w[i]; }
    POSB[10] = sum;
    POSB[0] = POS_MAGIC;                        /* last: the DSP takes a block only with its magic and the right sum */
    dd_publish(lat, lon);
}
#endif
