/*
 * DMR receiver core (see dmr_rx.h).
 *
 * Signal chain per 48 kHz input sample:
 *   RRC matched filter (81 taps) -> history ring -> BS and MS sync correlators
 *   (24 symbol-spaced taps, variance-normalised) -> peak picker.
 * BS syncs come from repeaters and duplex hotspots, MS syncs from simplex hotspots (MMDVMHost Duplex=0) and radios.
 * On a voice sync (burst A) the burst is sliced using gain/offset fitted
 * on the sync symbols, and bursts B..F of the superframe are scheduled on the
 * 60 ms flywheel (with a small timing search, decision-directed re-fit).
 * Each voice burst yields 3 x 72-bit AMBE+2 frames -> de-interleaved -> callback.
 *
 * The AMBE interleave tables rW/rX/rY/rZ are from DSD (ISC licence,
 * Copyright (C) 2010 DSD Author).
 */
#include "dmr_rx.h"
#include "ambe_soft.h"
#include "dmr_rrc.h"
#include "m17_rrc.h"            /* the same length: the matched filter of an M17-only channel (dmr_rx_filter) */

/* rarely executed code -> DDR on the DSP */
#ifdef __TMS320C6X__
#define RX_COLD __attribute__((section(".ddrtext"), noinline))
#define RX_COLDDATA __attribute__((section(".ddrbss")))
#define RX_SMALL __attribute__((section(".ddrtext"), noinline))   /* integer code, once per burst or less */
#else
#define RX_COLD
#define RX_SMALL
#define RX_COLDDATA
#endif

#define BS_VOICE_SYNC  0x755FD7DF75F7ULL     /* BS-sourced voice; BS data = symbol-negated */
#define MS_VOICE_SYNC  0x7F7D5DD57DFDULL     /* MS-sourced voice, the same way; its correlation with the BS sync is 0 */
#ifndef DMR_SYNC_THR
#define DMR_SYNC_THR   0.86f                 /* real syncs ~0.98; noise false-hit rate ~2.7/s at 0.80 */
#endif
#define SYNC_THR2      (DMR_SYNC_THR * DMR_SYNC_THR)
#define FLY_SPACING    2880u                 /* 60 ms: same timeslot, next burst */
#ifndef DMR_FLY_SEARCH
#ifdef __TMS320C6X__
#define DMR_FLY_SEARCH 1                     /* on-radio stream is continuous: timing is exact */
#else
#define DMR_FLY_SEARCH 3                     /* host tests use gappy USB recordings */
#endif
#endif
#define DUE_AFTER      600u                  /* samples after sync end until burst complete */
#define PEND_LATE      (DMR_RB - 780 - 600)  /* a burst starts 780 before its sync's end: this long after due, the ring overwrites it */

static const signed char rW[36] = {0,1,0,1,0,1, 0,1,0,1,0,1, 0,1,0,1,0,1, 0,1,0,1,0,2, 0,2,0,2,0,2, 0,2,0,2,0,2};
static const signed char rX[36] = {23,10,22,9,21,8, 20,7,19,6,18,5, 17,4,16,3,15,2, 14,1,13,0,12,10, 11,9,10,8,9,7, 8,6,7,5,6,4};
static const signed char rY[36] = {0,2,0,2,0,2, 0,2,0,3,0,3, 1,3,1,3,1,3, 1,3,1,3,1,3, 1,3,1,3,1,3, 1,3,1,3,1,3};
static const signed char rZ[36] = {5,3,4,2,3,1, 2,0,1,13,0,12, 22,11,21,10,20,9, 19,8,18,7,17,6, 16,5,15,4,14,3, 13,2,12,1,11,0};

static signed char sync_sym[2][24];           /* [0] BS, [1] MS */
static float sync_symf[2][24];
static uint32_t sf_counter;

#define YAT(rx, tt) DMR_YAT(rx, tt)

static int slice(float v)
{
    if (v >= 2.0f) return 3;
    if (v >= 0.0f) return 1;
    if (v >= -2.0f) return -1;
    return -3;
}

static int sym2dibit(int s) { return s == 3 ? 1 : s == 1 ? 0 : s == -1 ? 2 : 3; }

/* least squares y = g*s + c over n points; returns residual sum of squares */
RX_COLD static float ls_fit(const float *yv, const float *s, int n, float *g, float *c)   /* per burst: in DDR (fast enough per burst) */
{
    float sy = 0, ss = 0, s1 = 0, y1 = 0, r = 0;
    int i;
    for (i = 0; i < n; i++) { sy += s[i] * yv[i]; ss += s[i] * s[i]; s1 += s[i]; y1 += yv[i]; }
    {
        float den = n * ss - s1 * s1;
        if (den <= 0.0f) { *g = 0; *c = 0; return 1e30f; }
        *g = (n * sy - s1 * y1) / den;
        *c = (y1 - *g * s1) / n;
    }
    for (i = 0; i < n; i++) { float e = yv[i] - (*g * s[i] + *c); r += e * e; }
    return r;
}

/* sample offsets of the 108 payload symbols relative to ts (last sync-field symbol) */
static int32_t pay_off[108];
static void init_pay_off(void)
{
    int j;
    for (j = 0; j < 108; j++) pay_off[j] = j < 54 ? -(77 - j) * DMR_SPS : (j - 54 + 1) * DMR_SPS;
}
#define payload_time(ts, j) ((uint32_t)((ts) + (uint32_t)pay_off[j]))

/* the value between two samples, fr of a sample (-0.5 .. 0.5) behind tt: on the line through them */
RX_COLD static float yfr(dmr_rx_t *rx, uint32_t tt, float fr)
{
    float v0;
    if (fr < 0) { tt--; fr += 1.0f; }
    v0 = YAT(rx, tt);
    return v0 + fr * (YAT(rx, tt + 1) - v0);
}
/* where between the samples a burst lies: the lowest point of the parabola through the error at the best sample and at
   the ones before and behind it */
RX_COLD static float frac_min(float em, float e0, float ep)
{
    float den = em - 2.0f * e0 + ep, f;
    if (!(den > 1e-9f)) return 0.0f;
    f = 0.5f * (em - ep) / den;
    return f > 0.5f ? 0.5f : f < -0.5f ? -0.5f : f;
}

static float slice_err(dmr_rx_t *rx, uint32_t ts, float g, float c)
{
    float e = 0, ig = 1.0f / g;
    int j;
    for (j = 0; j < 108; j++) {
        float v = (YAT(rx, payload_time(ts, j)) - c) * ig;
        float d = v - (float)slice(v);
        e += d * d;
    }
    return e;
}

RX_SMALL static void add_pend(dmr_rx_t *rx, uint32_t ts, int burst, int search, uint32_t sf, int ms);
/* a superframe whose sync word the detector missed (DMR_SYNC_THR: in noise one in twenty at the edge of reception, and
   with it went six bursts, 360 ms of speech). A call's superframes follow one another, so burst A is looked for where
   it is due, a superframe after the last: its 24 sync symbols fitted as always, and taken when the fit leaves less than
   FLY_A_ERR of them unexplained (a correlation of 0.71, against the detector's 0.86; noise gets there once in thousands
   of tries). FLY_A_MAX such superframes in a row at most; a sync word found at the place, voice or data, takes over */
#ifndef FLY_A_ERR
#define FLY_A_ERR  (24.0f * 9.0f)                 /* squared, in symbol steps: as much as the 24 sync symbols themselves */
#endif
#define FLY_A_MAX  4
/* a slot's burst clock. Where a burst lies, its own symbols in noise say only roughly; the bursts of a call follow one
   another every 60 ms of the sender's clock, so all of them say it well: position and rate as a straight line through
   them (see ysf_rx.c TRK_A). One clock for each of the two slots; d, fr: the burst's own measure in, the clock's out */
#ifndef DTRK_A
#define DTRK_A    0.3f
#define DTRK_B    0.05f
#define DTRK_CLIP 3.0f
#endif
#define DTRK_RMAX 0.9f                            /* samples per burst: 300 ppm */
RX_COLD static void slot_clock(dmr_rx_t *rx, dmr_pend_t *p, int *d, float *fr)
{
    int k, use = -1, ip;
    int32_t diff = 0, dk = 0;
    float meas = (float)*d + *fr, pred, err, n, a, b, o;
    dmr_clk_t *c;
    for (k = 0; k < 2 && use < 0; k++) {
        c = &rx->clk[k];
        if (!c->n) continue;
        diff = (int32_t)(p->ts - c->t);
        dk = (diff + (int32_t)FLY_SPACING / 2) / (int32_t)FLY_SPACING;
        if (diff > 0 && dk >= 1 && dk <= 12 && diff - dk * (int32_t)FLY_SPACING > -20 && diff - dk * (int32_t)FLY_SPACING < 20) use = k;
    }
    if (use < 0) {                                /* a new call: the clock that has been still the longest */
        use = !rx->clk[0].n ? 0 : !rx->clk[1].n ? 1 : (int32_t)(rx->clk[0].t - rx->clk[1].t) < 0 ? 0 : 1;
        c = &rx->clk[use];
        c->t = p->ts; c->off = meas; c->rate = 0; c->n = 1;
        return;
    }
    c = &rx->clk[use];
    pred = c->off + (float)dk * c->rate - (float)(diff - dk * (int32_t)FLY_SPACING);
    err = meas - pred;
    if (err > DTRK_CLIP) err = DTRK_CLIP; else if (err < -DTRK_CLIP) err = -DTRK_CLIP;
    n = (float)(c->n + 3);
    a = 2.0f * (2.0f * n - 1.0f) / (n * (n + 1.0f)); b = 6.0f / (n * (n + 1.0f));
    if (a < DTRK_A) a = DTRK_A;
    if (b < DTRK_B) b = DTRK_B;
    o = pred + a * err;
    c->rate += b * err / (float)dk;
    if (c->rate > DTRK_RMAX) c->rate = DTRK_RMAX; else if (c->rate < -DTRK_RMAX) c->rate = -DTRK_RMAX;
    c->t = p->ts; c->off = o;
    if (c->n < 100) c->n++;
    ip = (int)(o + (o >= 0 ? 0.5f : -0.5f));
    *d = ip; *fr = o - (float)ip;
}

/* burst A taken where it was due: its bursts B to F, and the next burst A to look for */
RX_COLD static void fly_a(dmr_rx_t *rx, dmr_pend_t *p, int best_d)
{
    int m;
    p->sf = ++sf_counter;
    rx->n_sync_voice++; rx->n_sync_fly++;
    for (m = 1; m <= 5; m++) add_pend(rx, p->ts + (uint32_t)best_d + FLY_SPACING * (uint32_t)m, m, DMR_FLY_SEARCH, p->sf, p->ms);
    if (p->fly < FLY_A_MAX) {
        add_pend(rx, p->ts + (uint32_t)best_d + FLY_SPACING * 6u, 0, DMR_FLY_SEARCH, 0, p->ms);
        for (m = 0; m < DMR_MAXPEND; m++)
            if (rx->pend[m].used && rx->pend[m].burst == 0 && !rx->pend[m].st && !rx->pend[m].fly && rx->pend[m].sf == 0) rx->pend[m].fly = (int8_t)(p->fly + 1);
    }
}

static char s_fr[4][24];
static unsigned char s_rel[2][108] RX_COLDDATA;    /* how sure each dibit's first and second bit is (burst_out) */

/* one 72-bit voice frame as it stands in a burst (36 dibits) -> the four rows the vocoder takes. YSF V/D mode 1 sends its
   voice in the same frames (ysf_rx.c) */
RX_COLD void dmr_voice_rows(const unsigned char dib[36], char fr[4][24])
{
    int i;
    for (i = 0; i < 4 * 24; i++) ((char *)fr)[i] = 0;
    for (i = 0; i < 36; i++) {
        fr[(int)rW[i]][(int)rX[i]] = (char)((dib[i] >> 1) & 1);
        fr[(int)rY[i]][(int)rZ[i]] = (char)(dib[i] & 1);
    }
}

/* the frame's two Golay words decoded with how sure each dibit's first (rh) and second bit (rl) is: ambe_soft.h */
RX_COLD int dmr_voice_soft(char fr[4][24], const unsigned char rh[36], const unsigned char rl[36])
{
    static uint8_t rel[2][24] RX_COLDDATA;
    int i;
    for (i = 0; i < 36; i++) {
        if (rW[i] < 2) rel[(int)rW[i]][(int)rX[i]] = rh[i];
        if (rY[i] < 2) rel[(int)rY[i]][(int)rZ[i]] = rl[i];
    }
    return ambe_soft(fr, (const uint8_t (*)[24])rel);
}

RX_COLD static void emit_frames(dmr_rx_t *rx, const unsigned char dib[108], int burst, int soft /* s_rel belongs to dib */)
{
    int f, i;
    for (f = 0; f < 3; f++) {
        char (*fr)[24] = s_fr;
        for (i = 0; i < 4 * 24; i++) ((char *)fr)[i] = 0;
        for (i = 0; i < 36; i++) {
            int d = dib[f * 36 + i];
            fr[(int)rW[i]][(int)rX[i]] = (char)((d >> 1) & 1);
            fr[(int)rY[i]][(int)rZ[i]] = (char)(d & 1);
        }
        if (soft) {
            dmr_voice_soft(fr, &s_rel[0][f * 36], &s_rel[1][f * 36]);
        }
        rx->n_frames++;
        if (rx->voice_cb) rx->voice_cb(rx->ctx, fr, burst, f);
    }
}

/* ---- colour code ----
 * Slot type: Golay(20,8) over CC | data type, up to 3 bit errors corrected; EMB: QR(16,7) over CC | PI | LCSS, up to 2.
 * Rows as in dmr_tx.c (parity for data bit k, LSB first). Nearest codeword by search. */
static const uint16_t g2087_rows[8] = { 0xB08E, 0xE093, 0x70A9, 0x60DC, 0x7036, 0xD06C, 0x90D9, 0xA03D };
static const uint16_t qr1676_rows[7] = { 0x0273, 0x04E5, 0x09C9, 0x11E2, 0x21B7, 0x411E, 0x804F };
#define CC_HOLD 48000u                        /* 1 s without a good slot type / EMB: unknown again */

static uint16_t g2087_cw[256] RX_COLDDATA, qr1676_cw[128] RX_COLDDATA;   /* parity (12 / 9 bits) by data bits */

RX_SMALL static void cc_tables(void)
{
    int v, k;
    for (v = 0; v < 256; v++) {
        uint32_t c = 0;
        for (k = 0; k < 8; k++) if (v >> k & 1) c ^= g2087_rows[k];
        g2087_cw[v] = (uint16_t)((c & 0xFF) << 4 | (c >> 12));
    }
    for (v = 0; v < 128; v++) {
        uint32_t c = 0;
        for (k = 0; k < 7; k++) if (v >> k & 1) c ^= qr1676_rows[k];
        qr1676_cw[v] = (uint16_t)(c & 0x1FF);
    }
}

/* data bits of the codeword within max errors, -1 if none (unique: the codes' distances are 8 and 6). The codes are
   systematic, so a clean word is found at once */
RX_COLD static int fec_near(uint32_t w, const uint16_t *cw, int n, int sys, int max)
{
    int v;
    if (cw[w >> sys] == (w & ((1u << sys) - 1u))) return (int)(w >> sys);
    for (v = 0; v < n; v++) {
        uint32_t x = ((uint32_t)v << sys | cw[v]) ^ w;
        x = x - (x >> 1 & 0x55555555u);
        x = (x & 0x33333333u) + (x >> 2 & 0x33333333u);
        x = (x + (x >> 4)) & 0x0F0F0F0Fu;
        if ((int)(x * 0x01010101u >> 24) <= max) return v;
    }
    return -1;
}

RX_SMALL static void cc_seen(dmr_rx_t *rx, int cc)
{
    if (rx->cc_rx >= 0 && rx->t - rx->cc_t > CC_HOLD) rx->cc_rx = -1;
    if (cc < 0) return;
    if (rx->cc_rx < 0 || cc == rx->cc_rx || cc == rx->cc_alt) { rx->cc_rx = cc; rx->cc_alt = -1; rx->cc_t = rx->t; }
    else rx->cc_alt = cc;                     /* one odd reading can be noise: wait for a second */
}

/* may this burst's content go out? Unknown counts as no: a late entry loses burst A (60 ms) at most */
RX_SMALL static int cc_pass(dmr_rx_t *rx)
{
    if (rx->cc_want < 0 || rx->cc_rx == rx->cc_want) return 1;
    rx->n_cc_drop++;
    return 0;
}

/* The block codes of ETSI TS 102 361-1 B.3, a row to a word: column 0 in bit 15. ham_syn: the syndrome of a single error
   at each place. All five bits are (16,11,4), the lower four without column 15 (15,11,3), those of places 2..14 (13,9,3).
   ham_row: 0 = was right, 1 = one bit corrected, -1 = more errors than that */
static const unsigned char ham_syn[16] = { 25, 11, 31, 7, 14, 21, 26, 13, 19, 22, 28, 1, 2, 4, 8, 16 };
RX_SMALL static int ham_row(uint16_t *w, unsigned mask)
{
    unsigned s = 0, f = 0, v = *w;
    int i;
    for (i = 0; i < 16; i++) s ^= ham_syn[i] & (0u - (v >> (15 - i) & 1u));
    s &= mask;
    if (!s) return 0;
    for (i = 0; i < 16; i++) f = f << 1 | ((ham_syn[i] & mask) == s);      /* no early exit: always the same time */
    *w = (uint16_t)(v ^ f);
    return f ? 1 : -1;
}

/* n data bits, from bit 15 - skip of w down, to the end of a byte string; *acc: bits not yet a whole byte, *k: all so far */
static void put_data(unsigned char *by, unsigned *acc, int *k, unsigned w, int skip, int n)
{
    int left = (*k & 7) + n;
    *acc = *acc << n | (w >> (16 - skip - n) & ((1u << n) - 1u));
    for (*k += n; left >= 8; left -= 8) by[(*k - left) >> 3] = (unsigned char)(*acc >> (left - 8));
}

/* the full embedded LC (ETSI TS 102 361-1 B.2.1): 128 bits column-wise into 8 rows of 16, rows 0..6 Hamming
   (16,11,4), row 7 column parity; 72 LC bits + a 5-bit checksum (sum of the 9 LC bytes mod 31). One error in each row is
   corrected; the column parity and the checksum then have to be right (dmr_lc_test: about one wrong LC in a million at 8 % errors).
   Voice LCs (FLCO 0 group, 3 private) go out to lc_cb, the talker alias (FLCO 4 header, 5..7 block 1..3, standard
   feature set, not protected) to dmr_rx_ta_cb; GPS info does not */
dmr_ta_cb dmr_rx_ta_cb;
RX_COLD static void emb_lc(dmr_rx_t *rx, int s, uint32_t ts)
{
    uint16_t r[8];
    unsigned char by[9];
    unsigned sum = 0, crc = 0, acc = 0, par = 0;
    int i, c, k = 0;
    for (i = 0; i < 8; i++) {
        unsigned w = 0;
        for (c = 0; c < 16; c++) w = w << 1 | rx->emb[s][8 * c + i];
        r[i] = (uint16_t)w;
    }
    for (i = 0; i < 7; i++) if (ham_row(&r[i], 31) < 0) { rx->n_elc_bad++; return; }
    for (i = 0; i < 8; i++) par ^= r[i];
    if (par) { rx->n_elc_bad++; return; }
    for (i = 0; i < 7; i++) {                       /* 11 data bits of rows 0, 1; 10 of rows 2..6 (bit 10: checksum) */
        put_data(by, &acc, &k, r[i], 0, i < 2 ? 11 : 10);
        if (i >= 2) crc = crc << 1 | (r[i] >> 5 & 1u);
    }
    for (i = 0; i < 9; i++) sum += by[i];
    if (sum % 31 != crc) { rx->n_elc_bad++; return; }
    rx->n_elc_ok++;
    if ((by[0] & 0xBC) == 4 && !by[1]) { if (dmr_rx_ta_cb) dmr_rx_ta_cb(rx->ctx, ts, by[0] & 3, by + 2); return; }
    if ((by[0] & 0x3F) != 0 && (by[0] & 0x3F) != 3) return;
    rx->lc_ts = ts;
    rx->lc_so = by[2];
    if (rx->lc_cb)
        rx->lc_cb(rx->ctx, 1, by[0] & 0x3F, by[1],
                  ((uint32_t)by[3] << 16) | ((uint32_t)by[4] << 8) | by[5],
                  ((uint32_t)by[6] << 16) | ((uint32_t)by[7] << 8) | by[8]);
}

/* the embedded LC assembler of the slot a burst at ts lies on: a repeater's two slots alternate every 30 ms, so one
   assembler for both mixed their fragments and no embedded LC came through while both slots carried voice (a call
   joined late on one slot stayed unknown, and with a TG filter muted, 2026-12-23). A burst within EMB_TOL of a slot's
   last one on the 60 ms grid (and less than 1 s after it) is that slot's; otherwise it takes the older assembler */
#define EMB_GRID (288 * DMR_SPS)
#define EMB_TOL  (40 * DMR_SPS)
RX_COLD static int emb_slot(dmr_rx_t *rx, uint32_t ts)
{
    int s;
    for (s = 0; s < 2; s++) {
        int32_t d = (int32_t)(ts - rx->emb_t[s]) % EMB_GRID;
        if (d < 0) d += EMB_GRID;
        if (ts - rx->emb_t[s] < 48000u && (d <= EMB_TOL || d >= EMB_GRID - EMB_TOL)) break;
    }
    if (s == 2) { s = ts - rx->emb_t[0] > ts - rx->emb_t[1] ? 0 : 1; rx->emb_n[s] = -1; }
    rx->emb_t[s] = ts;
    return s;
}

/* voice burst B..F: EMB = the first and last 4 symbols of the 24-symbol field that holds the sync in burst A; the
   16 symbols between them carry a 32-bit fragment of the embedded signalling (LCSS: 1 first, 3 more, 2 last) */
RX_COLD static void emb_cc(dmr_rx_t *rx, uint32_t ts, float g, float c)
{
    float ig = 1.0f / g;
    uint32_t w = 0;
    int k, v, lcss, s = emb_slot(rx, ts);
    int *n = &rx->emb_n[s];
    for (k = 0; k < 8; k++)
        w = w << 2 | (uint32_t)sym2dibit(slice((YAT(rx, ts - (uint32_t)(k < 4 ? 23 - k : 7 - k) * DMR_SPS) - c) * ig));
    v = fec_near(w, qr1676_cw, 128, 9, 2);
    if (rx->pol_seen < 2 && qr1676_cw[w >> 9] == (w & 0x1FFu)) rx->pol_seen++;   /* two clean EMBs: voice, this way round (pol_data) */
    cc_seen(rx, v < 0 ? -1 : v >> 3);
    if (v < 0 || !rx->lc_cb) { *n = -1; return; }
    lcss = v & 3;
    if (lcss == 1) *n = 0;
    else if (lcss != 3 && lcss != 2) { *n = -1; return; }   /* 0: a single fragment (RC, null) */
    if (*n < 0 || *n > 3 || (lcss == 2) != (*n == 3)) { *n = -1; return; }
    for (k = 0; k < 16; k++) {
        int d = sym2dibit(slice((YAT(rx, ts - (uint32_t)(19 - k) * DMR_SPS) - c) * ig));
        rx->emb[s][*n * 32 + 2 * k] = (uint8_t)(d >> 1 & 1);
        rx->emb[s][*n * 32 + 2 * k + 1] = (uint8_t)(d & 1);
    }
    if (++*n == 4) { *n = -1; if (cc_pass(rx)) emb_lc(rx, s, ts); }
}

/* scratch kept static: the DSP task stack is small and of unknown size */
static float s_yv[108], s_sv[108], s_ys[24], s_ss[24];
static unsigned char s_dib[108];

/* The polarity, found out at the first data burst. A data burst upside down has the voice sync and went to the vocoder as
   three frames of noise, its LC unread, until on_sync had seen three such pairs 60 ms apart (a downlink: 4 bursts and the
   call's header gone with them, so an encrypted call was played until its first embedded LC) or five "data" syncs a
   superframe apart (a radio heard direct: 1.8 s of the call silent). Its slot type tells at once: 20 bits, a (20,8) word
   with one of the eleven data types; speech in that place makes one by chance once in 6000 bursts A, and of a weak
   signal's voice the syncs alone may never prove the polarity (pol_ok). So this is tried only until the polarity was
   found out once (pol_seen 2): proven or turned by on_sync, a data burst's slot type read clean, or two EMBs of voice
   bursts B..F read clean (upside down no EMB passes, not even with two errors: src/test/pol_test.c). That is the first
   burst A of the first call at most; the learned polarity is kept from then on, as before.
   Found: the input is turned, and all that was filtered so far with it, so that this very burst is read as the data
   burst it is and the next one, already coming in, is whole. 1 = p is a data burst now */
RX_COLD static int pol_data(dmr_rx_t *rx, dmr_pend_t *p, int d, float g, float c)
{
    float ig = -1.0f / g;
    uint32_t w = 0;
    int i, k;
    for (k = 49; k < 59; k++) w = w << 2 | (uint32_t)sym2dibit(slice((YAT(rx, payload_time(p->ts + d, k)) - c) * ig));
    if (g2087_cw[w >> 12] != (w & 0xFFFu) || (w >> 12 & 15u) > 10u) return 0;
    if (rx->cc_want >= 0 && (int)(w >> 16) != rx->cc_want) return 0;      /* with the channel's colour code known: once in 100000 */
    rx->pol = -rx->pol; rx->pol_seen = 2; rx->n_pol_flips++;
    for (i = 0; i < 256; i++) rx->xin[i] = -rx->xin[i];
    for (i = 0; i < DMR_RB; i++) rx->y[i] = -rx->y[i];
    for (i = 0; i < DMR_SPS * 48; i++) ((float *)rx->ph)[i] = -((float *)rx->ph)[i];
    for (i = 0; i < DMR_SPS * (1 + DMR_MAXAUX); i++) ((double *)rx->ph_s)[i] = -((double *)rx->ph_s)[i];
    for (i = 0; i < DMR_MAXAUX; i++) rx->aux_sign[i] = -rx->aux_sign[i];
    rx->trk_sign = -rx->trk_sign;
    /* the syncs seen so far were the other kind each: the proof (pol_ok, our transmit timing hangs on it) starts anew */
    for (i = 0; i < 2; i++) { uint32_t t = rx->pos_ts[i]; rx->pos_ts[i] = rx->neg_ts[i]; rx->neg_ts[i] = t; }
    i = rx->pos_n; rx->pos_n = rx->neg_n; rx->neg_n = i;
    rx->inv_score = rx->inv_run = 0; rx->pol_ok = 0; rx->pol_n = 0;
    rx->cach_new = 0;                             /* a TACT read upside down: TS1 and TS2 swapped */
    for (i = 0; i < DMR_MAXPEND; i++) {           /* "voice" bursts A waiting: data bursts; their flywheel bursts: none */
        dmr_pend_t *q = &rx->pend[i];
        if (q->used && !q->burst && !q->fly && !q->st) q->burst = -1;
        else q->used = 0;
    }
    return 1;
}

/* a voice burst, first part: timing and levels. 1 = the second part (burst_out) is next, in a later call: together they
   were the receiver's worst block (67k cycles) */
static int decode_burst(dmr_rx_t *rx, dmr_pend_t *p)
{
    float g = p->g, c = p->b, best_e = 1e30f, *yv = s_yv, *sv = s_sv, ev[2 * 3 + 3];
    int d, best_d = 0, j;
    p->fr = 0;

    if (p->burst == 0) {
        /* timing + levels from the 24 known sync symbols */
        for (d = -DMR_FLY_SEARCH; d <= DMR_FLY_SEARCH; d++) {
            float *ys = s_ys, *ss = s_ss, gg, cc, r;
            int k;
            for (k = 0; k < 24; k++) { ys[k] = YAT(rx, p->ts + d - (uint32_t)(23 - k) * DMR_SPS); ss[k] = sync_sym[p->ms][k]; }
            r = ls_fit(ys, ss, 24, &gg, &cc);
            ev[d + DMR_FLY_SEARCH] = gg > 0 ? r / (gg * gg) : 1e30f;
            if (gg > 0 && r / (gg * gg) < best_e) { best_e = r / (gg * gg); best_d = d; g = gg; c = cc; }
        }
        if (best_d > -DMR_FLY_SEARCH && best_d < DMR_FLY_SEARCH && ev[best_d + DMR_FLY_SEARCH - 1] < 1e29f && ev[best_d + DMR_FLY_SEARCH + 1] < 1e29f)
            p->fr = frac_min(ev[best_d + DMR_FLY_SEARCH - 1], best_e, ev[best_d + DMR_FLY_SEARCH + 1]);
        if (p->fly && (!(g > 0) || best_e > FLY_A_ERR)) return 0;
        if (rx->pol_seen < 2 && !p->fly && g > 0 && pol_data(rx, p, best_d, g, c)) return 1;
        slot_clock(rx, p, &best_d, &p->fr);
        if (p->fly) fly_a(rx, p, best_d);
        /* hand levels to the flywheel bursts of this superframe */
        for (j = 0; j < DMR_MAXPEND; j++)
            if (rx->pend[j].used && rx->pend[j].burst > 0 && rx->pend[j].sf == p->sf) {
                rx->pend[j].g = g; rx->pend[j].b = c; rx->pend[j].have_lv = 1;
            }
    } else {
        if (!p->have_lv || !(g > 0)) return 0;    /* no level estimate */
        for (d = -p->search; d <= p->search; d++) {
            float e = slice_err(rx, p->ts + d, g, c);
            if (d + p->search < (int)(sizeof ev / sizeof ev[0])) ev[d + p->search] = e;
            if (e < best_e) { best_e = e; best_d = d; }
        }
        if (best_d > -p->search && best_d < p->search && best_d + p->search + 1 < (int)(sizeof ev / sizeof ev[0]))
            p->fr = frac_min(ev[best_d + p->search - 1], best_e, ev[best_d + p->search + 1]);
        slot_clock(rx, p, &best_d, &p->fr);
        /* decision-directed refit */
        {
            float ig = 1.0f / g;
            for (j = 0; j < 108; j++) {
                yv[j] = yfr(rx, payload_time(p->ts + best_d, j), p->fr);
                sv[j] = (float)slice((yv[j] - c) * ig);
            }
        }
        { float gg, cc; ls_fit(yv, sv, 108, &gg, &cc); if (gg > 0) { g = gg; c = cc; } }
    }
    p->g = g; p->b = c; p->d = (int8_t)best_d; p->st = 1;
    return 1;
}
/* second part: the symbols, colour code, embedded LC and voice frames */
static void burst_out(dmr_rx_t *rx, dmr_pend_t *p)
{
    float g = p->g, c = p->b;
    int best_d = p->d, j;
    unsigned char *dib = s_dib;
    {
        float ig = 1.0f / g;
        for (j = 0; j < 108; j++) {
            float v = (yfr(rx, payload_time(p->ts + best_d, j), p->fr) - c) * ig;
            dib[j] = (unsigned char)sym2dibit(slice(v));
            ambe_rel(v, &s_rel[0][j], &s_rel[1][j]);
        }
    }
    rx->n_voice_bursts++;
    if (rx->event_cb)
        rx->event_cb(rx->ctx, DMR_EV_VOICE_BURST, p->ts + best_d, (float)p->burst, g,
                     slice_err(rx, p->ts + best_d, g, c) / 108.0f);
    if (p->burst == 0) cc_seen(rx, -1); else emb_cc(rx, p->ts + (uint32_t)best_d, g, c);
    if (!cc_pass(rx)) return;
    emit_frames(rx, dib, p->burst, 1);
}


/* ---------------- Link Control (Voice LC Header / Terminator with LC) ----------------
 * BPTC(196,96): de-interleave index (a*181) % 196; behind bit 0, 13 rows of 15 bits, the data in the first 11 columns of
 * rows 0..8 without the first three (reserved).
 * RS(12,9) over GF(256) (poly 0x11D), syndromes at alpha^1..alpha^3 must be zero after
 * removing the CRC mask (0x969696 header, 0x999999 terminator). Validated on hotspot
 * captures (tools/dmr_lc.py). While the RS check fails, bit errors are corrected, columns Hamming (13,9,3), then rows
 * 0..8 (15,11,3), and it is tried again, BPTC_PASSES times at most. */
#define BPTC_PASSES 4
/* all 15 columns at once: bit k of every column's syndrome is a word, and so are the columns with their error in row r */
RX_SMALL static int ham_cols(uint16_t *m)
{
    unsigned s[4] = { 0, 0, 0, 0 };
    int r, k;
    for (r = 0; r < 13; r++) for (k = 0; k < 4; k++) if (ham_syn[r + 2] >> k & 1) s[k] ^= m[r];
    if (!(s[0] | s[1] | s[2] | s[3])) return 0;
    for (r = 0; r < 13; r++) {
        unsigned f = 0xFFFFu;
        for (k = 0; k < 4; k++) f &= ham_syn[r + 2] >> k & 1 ? s[k] : ~s[k];
        m[r] ^= (uint16_t)f;
    }
    return 1;
}
static unsigned char gf_exp[512] RX_COLDDATA, gf_log[256] RX_COLDDATA, bptc_idx[196] RX_COLDDATA;
static int lc_tables_ok;

RX_SMALL static void lc_tables(void)
{
    int i, x = 1;
    for (i = 0; i < 255; i++) { gf_exp[i] = (unsigned char)x; gf_log[x] = (unsigned char)i; x <<= 1; if (x & 0x100) x ^= 0x11D; }
    for (i = 255; i < 512; i++) gf_exp[i] = gf_exp[i - 255];
    for (i = 0; i < 196; i++) bptc_idx[i] = (unsigned char)((i * 181) % 196);
    lc_tables_ok = 1;
}

static unsigned gmul(unsigned a, unsigned b) { return (a && b) ? gf_exp[gf_log[a] + gf_log[b]] : 0; }

static unsigned char s_bits[216] RX_COLDDATA;

/* an LC burst's payload bits -> rx->lc_m, for lc_run */
RX_COLD static void lc_load(dmr_rx_t *rx, const unsigned char *bits, int dt)
{
    int i, r, k, j;
    rx->lc_dt = dt;
    for (r = 0, k = 1; r < 13; r++) {
        unsigned w = 0;
        for (i = 0; i < 15; i++, k++) { j = bptc_idx[k]; w = w << 1 | bits[j < 98 ? j : j + 20]; }
        rx->lc_m[r] = (uint16_t)(w << 1);
    }
}

RX_COLD static void lc_run(dmr_rx_t *rx)
{
    uint16_t *m = rx->lc_m;
    unsigned char by[12];
    unsigned mask = rx->lc_dt == 1 ? 0x96 : 0x99, sum = 0, acc;
    int i, r, k, j, pass, bad;
    for (pass = 0; ; pass++) {
        acc = 0; k = 0;
        put_data(by, &acc, &k, m[0], 3, 8);
        for (r = 1; r < 9; r++) put_data(by, &acc, &k, m[r], 0, 11);
        by[9] ^= mask; by[10] ^= mask; by[11] ^= mask;
        for (j = 1; j <= 3; j++) {
            for (i = 0, sum = 0; i < 12; i++) sum = gmul(sum, gf_exp[j]) ^ by[i];
            if (sum) break;
        }
        if (!sum) break;
        bad = 0;
        if (pass < BPTC_PASSES) {
            bad = ham_cols(m);
            for (r = 0; r < 9; r++) bad |= ham_row(&m[r], 15);
        }
        if (!bad) { rx->n_lc_bad++; return; }     /* enough passes, or all words right and the LC still wrong */
    }
    rx->n_lc_ok++;
    rx->lc_so = by[2];
    if (rx->lc_cb)
        rx->lc_cb(rx->ctx, rx->lc_dt, by[0] & 0x3F, by[1],
                  ((uint32_t)by[3] << 16) | ((uint32_t)by[4] << 8) | by[5],
                  ((uint32_t)by[6] << 16) | ((uint32_t)by[7] << 8) | by[8]);
}

/* data burst: levels from the (negated) sync, slot type first, full slice only for dt 1/2. 1 = an LC: lc_run is next, in a
   later call, so that its error correction adds nothing to this block */
RX_COLD static int decode_data_burst(dmr_rx_t *rx, dmr_pend_t *p)
{
    float g = 0, c = 0, best_e = 1e30f, ig;
    int d, best_d = 0, j, dt, data;
    for (d = -DMR_FLY_SEARCH; d <= DMR_FLY_SEARCH; d++) {
        float *ys = s_ys, *ss = s_ss, gg, cc, r;
        int k;
        for (k = 0; k < 24; k++) { ys[k] = YAT(rx, p->ts + d - (uint32_t)(23 - k) * DMR_SPS); ss[k] = -(float)sync_sym[p->ms][k]; }
        r = ls_fit(ys, ss, 24, &gg, &cc);
        if (gg > 0 && r / (gg * gg) < best_e) { best_e = r / (gg * gg); best_d = d; g = gg; c = cc; }
    }
    if (!(g > 0)) return 0;
    ig = 1.0f / g;
    /* slot type = payload dibits 49..58 (bits 98..117); data type = bits 102..105 */
    for (j = 49; j < 59; j++) {
        int dib = sym2dibit(slice((YAT(rx, payload_time(p->ts + best_d, j)) - c) * ig));
        s_bits[2 * j] = (unsigned char)((dib >> 1) & 1); s_bits[2 * j + 1] = (unsigned char)(dib & 1);
    }
    {
        uint32_t w = 0;
        int v;
        for (j = 98; j < 118; j++) w = w << 1 | s_bits[j];
        v = fec_near(w, g2087_cw, 256, 12, 3);
        dt = v < 0 ? (int)(w >> 12 & 15) : v & 15;
        cc_seen(rx, v < 0 ? -1 : v >> 4);
        if (g2087_cw[w >> 12] == (w & 0xFFFu)) rx->pol_seen = 2;      /* a clean slot type: this way round (pol_data) */
        data = v >= 0 && dt >= 6 && dt <= 8 && rx->data_cb;
#ifdef DBG_SMS
        rx->dg[v < 0 ? 0 : dt == 3 ? 1 : dt >= 6 && dt <= 8 ? 2 : 3]++;
#endif
    }
    if (dt != 1 && dt != 2 && !data) return 0;
    if (!cc_pass(rx)) return 0;
    for (j = 0; j < 108; j++) {
        int dib;
        if (j >= 49 && j < 59) continue;
        dib = sym2dibit(slice((YAT(rx, payload_time(p->ts + best_d, j)) - c) * ig));
        s_bits[2 * j] = (unsigned char)((dib >> 1) & 1); s_bits[2 * j + 1] = (unsigned char)(dib & 1);
    }
    if (data) { rx->lc_ts = p->ts + (uint32_t)best_d; rx->data_cb(rx->ctx, dt, s_bits); return 0; }
    if (!lc_tables_ok) lc_tables();
    lc_load(rx, s_bits, dt);
    p->d = (int8_t)best_d; p->st = 1;
    return 1;
}

/* MMDVM terminal mode: a host's burst, already as bits (packed, MSB first). Payload dibit j is burst symbol j
   (j < 54) or j + 24 (after the 24-symbol sync / EMB field), as decode_burst lays them out. */
RX_COLD void dmr_rx_bits(dmr_rx_t *rx, const uint8_t b[33], int voice, int burst)
{
    int j, dt;
    for (j = 0; j < 108; j++) {
        int k = j < 54 ? j : j + 24;
        s_dib[j] = (unsigned char)((b[k >> 2] >> (6 - 2 * (k & 3))) & 3);
    }
    if (voice) { rx->n_voice_bursts++; emit_frames(rx, s_dib, burst, 0); return; }
    for (j = 0; j < 108; j++) { s_bits[2 * j] = (unsigned char)(s_dib[j] >> 1); s_bits[2 * j + 1] = (unsigned char)(s_dib[j] & 1); }
    dt = s_bits[102] << 3 | s_bits[103] << 2 | s_bits[104] << 1 | s_bits[105];
    if (dt != 1 && dt != 2) return;                    /* idle, CSBK, data: nothing to show */
    rx->n_sync_data++;
    if (!lc_tables_ok) lc_tables();
    lc_load(rx, s_bits, dt);
    lc_run(rx);
}

RX_SMALL static void add_pend(dmr_rx_t *rx, uint32_t ts, int burst, int search, uint32_t sf, int ms)
{
    int i;
    for (i = 0; i < DMR_MAXPEND; i++) {
        if (!rx->pend[i].used) {
            rx->pend[i].used = 1; rx->pend[i].ts = ts; rx->pend[i].due = ts + DUE_AFTER;
            rx->pend[i].burst = (signed char)burst; rx->pend[i].search = (short)search;
            rx->pend[i].sf = sf; rx->pend[i].ms = (int8_t)ms; rx->pend[i].st = 0; rx->pend[i].fly = 0; rx->pend[i].have_lv = 0; rx->pend[i].g = 0; rx->pend[i].b = 0;
            return;
        }
    }
}

#define POL_SPACING_TOL 24
#define POL_FLIP_SCORE  3
#define POL_VOICE_RUN   5
#define POL_PROOF       4      /* pol_n: two data sync pairs, or four voice ones, or a mix, with nothing against it in between */

RX_COLD static int near_n60(uint32_t a, uint32_t b, uint32_t n)      /* a n bursts of one slot after b */
{
    int32_t d = (int32_t)(a - b) - (int32_t)(n * FLY_SPACING);
    return d > -POL_SPACING_TOL && d < POL_SPACING_TOL;
}

/* CACH (12 symbols before the burst) -> TACT bits AT, TC, LS1, LS0 + Hamming H0..H2 at CACH bits
   0, 4, 8, 12, 14, 18, 22 (MMDVM DMRTX::createCACH); levels from a fit to the 24 sync symbols.
   Some simplex hotspots send BS syncs too, but key every burst: no CACH, noise in its place, and the three parity bits
   let one in eight through as a random timeslot. So the 12 symbols must also lie on the four levels: mean squared
   error below CACH_MAX_ERR (noise passes 2 % at most, before the parity; a CACH with 2 % symbol errors 80 %) */
#define CACH_MAX_ERR 0.25f
RX_COLD static void cach_tact(dmr_rx_t *rx, uint32_t ts, int sign)
{
    float ys[24], ss[24], g, c, ig, e = 0;
    int k, b[24], at, tc, ls1, ls0;
    for (k = 0; k < 24; k++) { ys[k] = YAT(rx, ts - (uint32_t)(23 - k) * DMR_SPS); ss[k] = (float)(sign * sync_sym[0][k]); }
    ls_fit(ys, ss, 24, &g, &c);
    if (!(g > 0)) return;
    ig = 1.0f / g;
    for (k = 0; k < 12; k++) {
        float v = (YAT(rx, ts - (uint32_t)(89 - k) * DMR_SPS) - c) * ig;
        int s = slice(v), d = sym2dibit(s);
        e += (v - (float)s) * (v - (float)s);
        b[2 * k] = (d >> 1) & 1; b[2 * k + 1] = d & 1;
    }
    if (e > 12.0f * CACH_MAX_ERR) { rx->n_cach_bad++; return; }
    at = b[0]; tc = b[4]; ls1 = b[8]; ls0 = b[12];
    if (b[14] != (at ^ tc ^ ls1) || b[18] != (tc ^ ls1 ^ ls0) || b[22] != (at ^ tc ^ ls0)) { rx->n_cach_bad++; return; }
    rx->n_cach_ok++;
    rx->cach_ts = ts; rx->cach_tc = tc; rx->cach_new = 1; rx->cach_sure = rx->pol_ok;
}

/* evidence for the polarity: w > 0 speaks for it, 0 against it */
RX_COLD static void pol_proof(dmr_rx_t *rx, int w)
{
    rx->pol_n = (int16_t)(!w ? 0 : rx->pol_n + w > POL_PROOF ? POL_PROOF : rx->pol_n + w);
    rx->pol_ok = rx->pol_n >= POL_PROOF;
    if (rx->pol_ok) rx->pol_seen = 2;
}

RX_COLD static void on_sync(dmr_rx_t *rx, uint32_t ts, int sign, float c2, int ms)
{
    int i;
    /* polarity check: same-sign syncs 60 ms apart (same slot; the other slot's
       syncs interleave at 30 ms, so look at the last two) are data/idle bursts.
       A radio or simplex hotspot sends only a few of those at a call's start and with the wrong polarity its whole
       call stayed silent: "data" syncs in the voice superframes' 360 ms raster, POL_VOICE_RUN in a row with none in
       between, are voice syncs. (Fewer in a row: idle bursts of a weak signal with most syncs lost look the same) */
    if (sign > 0) {
        uint32_t n;
        int at = 0;                                 /* bursts of this slot since its last "voice" sync */
        for (n = 1; n <= 6 && !at; n++)
            if ((rx->pos_n > 0 && near_n60(ts, rx->pos_ts[0], n)) || (rx->pos_n > 1 && near_n60(ts, rx->pos_ts[1], n))) at = (int)n;
        /* closer than a superframe: those are data syncs upside down. One pair a superframe apart proves little: of a
           weak signal's data syncs, upside down, any two may be left (src/test/pol_test.c) */
        if (at) pol_proof(rx, at == 6 ? 1 : 0);
        if ((rx->pos_n > 0 && near_n60(ts, rx->pos_ts[0], 1)) || (rx->pos_n > 1 && near_n60(ts, rx->pos_ts[1], 1))) rx->inv_score++;
        else if ((rx->pos_n > 0 && near_n60(ts, rx->pos_ts[0], 6)) || (rx->pos_n > 1 && near_n60(ts, rx->pos_ts[1], 6))) rx->inv_run = 0;
        rx->pos_ts[1] = rx->pos_ts[0]; rx->pos_ts[0] = ts; if (rx->pos_n < 2) rx->pos_n++;
    } else {
        uint32_t n;
        int at = 0;                                 /* bursts of this slot since its last "data" sync */
        for (n = 1; n <= 6 && !at; n++)
            if ((rx->neg_n > 0 && near_n60(ts, rx->neg_ts[0], n)) || (rx->neg_n > 1 && near_n60(ts, rx->neg_ts[1], n))) at = (int)n;
        if (at) pol_proof(rx, at < 6 ? 2 : 0);      /* a superframe apart: may be voice syncs upside down */
        if (at == 1 && rx->inv_score > 0) rx->inv_score--;
        if (at == 6) rx->inv_run++;
        else if (at) rx->inv_run = 0;
        rx->neg_ts[1] = rx->neg_ts[0]; rx->neg_ts[0] = ts; if (rx->neg_n < 2) rx->neg_n++;
    }
    if (rx->inv_score >= POL_FLIP_SCORE || rx->inv_run >= POL_VOICE_RUN) {
        rx->pol = -rx->pol;
        rx->inv_score = rx->inv_run = 0;
        rx->n_pol_flips++; rx->pol_seen = 2;
        rx->pos_n = rx->neg_n = 0;
        rx->pol_ok = rx->pol_n = 0;
        rx->cach_new = 0;
        rx->trk = 0;
        for (i = 0; i < DMR_MAXPEND; i++) rx->pend[i].used = 0;
        return;
    }
    if (!ms) cach_tact(rx, ts, sign);             /* only a downlink has a CACH */
    /* a sync at a flywheel slot ends that superframe's remaining flywheel bursts */
    for (i = 0; i < DMR_MAXPEND; i++) {
        dmr_pend_t *p = &rx->pend[i];
        if (p->used && p->fly && !p->st) {         /* found after all, or the call is over: no burst A to look for */
            int32_t dt = (int32_t)(ts - p->ts);
            if (dt > -40 && dt < 40) p->used = 0;
            continue;
        }
        if (p->used && p->burst > 0) {
            int32_t dt = (int32_t)(ts - p->ts);
            if (dt > -40 && dt < 40) {
                int k;
                uint32_t id = p->sf;
                for (k = 0; k < DMR_MAXPEND; k++)
                    if (rx->pend[k].used && rx->pend[k].burst > 0 && rx->pend[k].sf == id)
                        rx->pend[k].used = 0;
                if (rx->event_cb) rx->event_cb(rx->ctx, DMR_EV_SUPERFRAME_END, ts, 0, 0, 0);
            }
        }
    }
    if (rx->sync_only) {
        if (sign > 0) rx->n_sync_voice++; else rx->n_sync_data++;
        return;
    }
    if (sign > 0) {
        uint32_t sf = ++sf_counter;
        int m;
        rx->n_sync_voice++;
        if (rx->event_cb) rx->event_cb(rx->ctx, DMR_EV_SYNC_VOICE, ts, c2, 0, 0);
        add_pend(rx, ts, 0, 3, sf, ms);
        for (m = 1; m <= 5; m++) add_pend(rx, ts + FLY_SPACING * (uint32_t)m, m, DMR_FLY_SEARCH, sf, ms);
        add_pend(rx, ts + FLY_SPACING * 6u, 0, DMR_FLY_SEARCH, 0, ms);
        for (m = 0; m < DMR_MAXPEND; m++)
            if (rx->pend[m].used && rx->pend[m].burst == 0 && !rx->pend[m].fly && rx->pend[m].sf == 0) rx->pend[m].fly = 1;
    } else {
        rx->n_sync_data++;
        if (rx->event_cb) rx->event_cb(rx->ctx, DMR_EV_SYNC_DATA, ts, c2, 0, 0);
        if (rx->lc_cb) add_pend(rx, ts, -1, DMR_FLY_SEARCH, 0, ms);
    }
}

/* restart the sample stream after a gap (keeps learned polarity) */
RX_COLD void dmr_rx_restart(dmr_rx_t *rx)
{
    unsigned i;
    for (i = 0; i < DMR_MAXPEND; i++) rx->pend[i].used = 0;
    for (i = 0; i < 256; i++) rx->xin[i] = 0;
    for (i = 0; i < DMR_SPS * 48; i++) ((float *)rx->ph)[i] = 0;
    for (i = 0; i < DMR_SPS * (1 + DMR_MAXAUX); i++) { ((double *)rx->ph_s)[i] = 0; ((double *)rx->ph_q)[i] = 0; }
    rx->trk = 0; rx->pos_n = rx->neg_n = 0; rx->inv_score = rx->inv_run = 0; rx->pol_ok = rx->pol_n = 0;
    rx->clk[0].n = rx->clk[1].n = 0;
    rx->cc_rx = rx->cc_alt = -1;
    rx->cach_new = 0; rx->cach_ts = rx->t - 96001u;      /* the gap breaks the slot grid: no TACT until the next one (hook.c ts_of: 2 s) */
    for (i = 0; i < DMR_MAXAUX; i++) rx->aux_trk[i] = 0;
}

RX_COLD int dmr_rx_add_sync(dmr_rx_t *rx, const signed char *sym, int len, float thr, dmr_aux_cb cb, void *ctx)
{
    int a = rx->n_aux, k;
    float m = 0, en = 0;
    if (a >= DMR_MAXAUX || len < 4 || len > 24) return -1;
    for (k = 0; k < len; k++) m += sym[k];
    m /= (float)len;
    for (k = 0; k < 24; k++) rx->aux_sym[a][k] = 0;
    for (k = 0; k < len; k++) {
        float v = (float)sym[k] - m;
        rx->aux_sym[a][24 - len + k] = v;
        en += v * v;
    }
    rx->aux_thr2e[a] = thr * thr * en;
    rx->aux_ien[a] = 1.0f / en;
    rx->aux_head[a] = 24 - len;
    rx->aux_ilen[a] = 1.0f / (float)len;
    rx->aux_trk[a] = 0;
    rx->aux_cb[a] = cb; rx->aux_ctx[a] = ctx;
    rx->aux_on[a] = 1;
    rx->n_aux = a + 1;
    return a;
}

RX_COLD void dmr_rx_filter(dmr_rx_t *rx, int m17) { rx->taps = m17 ? m17_rrc_taps : dmr_rrc_taps; }

RX_COLD void dmr_rx_init(dmr_rx_t *rx, dmr_voice_cb vcb, dmr_event_cb ecb, void *ctx)
{
    unsigned i;
    unsigned char *z = (unsigned char *)rx;
    for (i = 0; i < sizeof(*rx); i++) z[i] = 0;
    rx->voice_cb = vcb; rx->event_cb = ecb; rx->ctx = ctx;
    rx->allow_decode = 1;
    rx->emb_n[0] = rx->emb_n[1] = -1;
    rx->cc_want = rx->cc_rx = rx->cc_alt = -1;
    rx->pol = 1.0f;
    rx->taps = dmr_rrc_taps;
    init_pay_off();
    cc_tables();
    for (i = 0; i < 48; i++) {
        unsigned m = i / 24, d = (unsigned)(((m ? MS_VOICE_SYNC : BS_VOICE_SYNC) >> (46 - 2 * (i % 24))) & 3u);
        sync_sym[m][i % 24] = (signed char)(d == 1 ? 3 : d == 0 ? 1 : d == 2 ? -1 : -3);
        sync_symf[m][i % 24] = (float)sync_sym[m][i % 24];
    }
}

void dmr_rx_process(dmr_rx_t *rx, const int16_t *x, int n)
{
    int s, k, i, a, ms;
    for (s = 0; s < n; s++) {
        uint32_t t = rx->t;
        unsigned xi = t & 127u, ph = t % DMR_SPS, pi = (t / DMR_SPS) % 24u;
        float acc, corr = 0, sum = 0, sq = 0, e, v = rx->pol * (float)x[s];
        const float *w;
        float *r;
        rx->xin[xi] = v; rx->xin[xi + 128] = v;
        /* symmetric FIR over a contiguous window w[0]=x[t-80] .. w[80]=x[t] */
        w = &rx->xin[xi + 128 - (DMR_RRC_NTAPS - 1)];
        {
            /* 40 symmetric pairs, 4 independent partial sums (breaks the ADDSP latency chain) */
            float a0 = 0, a1 = 0, a2 = 0, a3 = 0;
            const float *hh = rx->taps, *lo = w, *hi = w + DMR_RRC_NTAPS - 1;
#ifdef __TI_COMPILER_VERSION__
#pragma MUST_ITERATE(10, 10)         /* 40 pairs, 4 a pass: TI software-pipelines it */
#endif
            for (k = 0; k < (DMR_RRC_NTAPS - 1) / 2; k += 4) {
                a0 += hh[k]     * (lo[k]     + hi[-k]);
                a1 += hh[k + 1] * (lo[k + 1] + hi[-k - 1]);
                a2 += hh[k + 2] * (lo[k + 2] + hi[-k - 2]);
                a3 += hh[k + 3] * (lo[k + 3] + hi[-k - 3]);
            }
            acc = (a0 + a1) + (a2 + a3) + hh[(DMR_RRC_NTAPS - 1) / 2] * w[(DMR_RRC_NTAPS - 1) / 2];
        }
        YAT(rx, t) = acc;

        /* per-phase symbol ring: last 24 symbols at this sample phase, contiguous; running window sums */
        r = rx->ph[ph];
        {
            double *S = rx->ph_s[ph], *Q = rx->ph_q[ph];
            float old = r[pi], a2 = acc * acc;
            S[0] += (double)acc - (double)old; Q[0] += (double)a2 - (double)(old * old);
            for (a = 0; a < rx->n_aux; a++) {         /* symbol leaving a length-L window: L back = r[pi + 24 - L] */
                float lv = r[pi + rx->aux_head[a]];
                S[1 + a] += (double)acc - (double)lv; Q[1 + a] += (double)a2 - (double)(lv * lv);
            }
            r[pi] = acc; r[pi + 24] = acc;
            r = &r[pi + 1];                       /* r[0..23] = oldest..newest */
            if (pi == 2u * ph + 3u) {             /* exact recompute once per ring turn, each phase at another symbol: all
                                                     ten in one 0.5 ms block were a load peak */
                double s0 = 0, q0 = 0;
                for (k = 0; k < 24; k++) {
                    s0 += (double)r[k]; q0 += (double)(r[k] * r[k]);
                    for (a = 0; a < rx->n_aux; a++)
                        if (k == rx->aux_head[a]) { S[1 + a] = -s0 + (double)r[k]; Q[1 + a] = -q0 + (double)(r[k] * r[k]); }
                }
                for (a = 0; a < rx->n_aux; a++) { S[1 + a] += s0; Q[1 + a] += q0; }
                S[0] = s0; Q[0] = q0;
            }
        }

        if (t >= 24 * DMR_SPS + DMR_RRC_NTAPS) {
            {
                float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
                const float *bs = sync_symf[0];
                for (k = 0; k < 24; k += 4) {
                    c0 += bs[k] * r[k];         c1 += bs[k + 1] * r[k + 1];
                    c2 += bs[k + 2] * r[k + 2]; c3 += bs[k + 3] * r[k + 3];
                }
                corr = (c0 + c1) + (c2 + c3); sum = (float)rx->ph_s[ph][0]; sq = (float)rx->ph_q[ph][0];
            }
            /* extra patterns (YSF, M17, ...): Pearson correlation over their window (pattern zero-mean, so the
               window mean drops out of the cross term; window sums from the running totals) */
            for (a = 0; a < rx->n_aux; a++) {
                const float *ps = rx->aux_sym[a];
                if (!rx->aux_on[a]) continue;         /* not wanted on this band's channel (window sums kept) */
                float ca, c0 = 0, c1 = 0, sa = (float)rx->ph_s[ph][1 + a], qa = (float)rx->ph_q[ph][1 + a], ea;
                int h = rx->aux_head[a];
                for (k = h; k + 1 < 24; k += 2) { c0 += ps[k] * r[k]; c1 += ps[k + 1] * r[k + 1]; }
                if (k < 24) c0 += ps[k] * r[k];
                ca = c0 + c1;
                ea = qa - sa * sa * rx->aux_ilen[a];
                if (ea > 1e-3f && ca * ca > rx->aux_thr2e[a] * ea) {
                    float c2 = ca * ca / ea;
                    if (!rx->aux_trk[a] || c2 > rx->aux_best[a]) {
                        rx->aux_best[a] = c2; rx->aux_t[a] = t; rx->aux_sign[a] = ca > 0 ? 1 : -1;
                    }
                    rx->aux_trk[a] = 1;
                }
                if (rx->aux_trk[a] && (t - rx->aux_t[a]) > 6) {
                    rx->aux_trk[a] = 0;
                    rx->aux_cb[a](rx->aux_ctx[a], rx->aux_t[a], rx->aux_sign[a], rx->aux_best[a] * rx->aux_ien[a]);
                }
            }
            if (rx->dmr_off) { rx->t = t + 1; continue; }
            {                                         /* the MS sync: the stronger of the two counts */
                float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
                const float *mp = sync_symf[1];
                for (k = 0; k < 24; k += 4) {
                    c0 += mp[k] * r[k];         c1 += mp[k + 1] * r[k + 1];
                    c2 += mp[k + 2] * r[k + 2]; c3 += mp[k + 3] * r[k + 3];
                }
                c0 = (c0 + c1) + (c2 + c3);
                ms = c0 * c0 > corr * corr;
                if (ms) corr = c0;
            }
            e = sq - sum * sum * (1.0f / 24.0f);   /* variance * 24 */
            if (e > 1e-3f && corr * corr > SYNC_THR2 * 216.0f * e) {
                float c2 = corr * corr / (e * 216.0f);   /* only on candidate peaks */
                if (!rx->trk || c2 > rx->trk_best) {
                    rx->trk_best = c2; rx->trk_t = t; rx->trk_sign = corr > 0 ? 1 : -1; rx->trk_ms = ms;
                }
                rx->trk = 1;
            }
            if (rx->trk && (t - rx->trk_t) > 6) {
                rx->trk = 0;
                on_sync(rx, rx->trk_t, rx->trk_sign, rx->trk_best, rx->trk_ms);
            }
        }
        rx->t = t + 1;
    }
    /* service due burst decodes once per block; at most one per call to bound the
       worst-case block time (others wait <= 0.5 ms, well inside the ring look-back).
       Burst A (sync) entries first so their levels propagate to B..F. */
    {
        int best = -1;
        for (i = 0; i < DMR_MAXPEND; i++) {
            dmr_pend_t *p = &rx->pend[i];
            int32_t late = (int32_t)(rx->t - p->due);
            /* decoding was off (an M17 call on the other band): no old LC, no noise. Burst A's sync, 540 later, still has the
               levels for B..F: only its second step is dropped */
            if (p->used && late > (p->burst || p->st ? PEND_LATE : PEND_LATE + 540)) p->used = 0;
            if (p->used && late >= 0 &&
                (best < 0 || p->st > rx->pend[best].st || (p->st == rx->pend[best].st && (p->burst < rx->pend[best].burst ||
                 (p->burst == rx->pend[best].burst && (int32_t)(p->due - rx->pend[best].due) < 0)))))
                best = i;
        }
        if (best >= 0 && rx->allow_decode) {
            uint32_t t0 = rx->tsc ? rx->tsc() : 0;
            int more = 0;
            if (rx->pend[best].burst < 0) {
                if (rx->pend[best].st) { rx->lc_ts = rx->pend[best].ts + (uint32_t)(int32_t)rx->pend[best].d; lc_run(rx); }
                else more = decode_data_burst(rx, &rx->pend[best]);
            } else if (rx->pend[best].st) burst_out(rx, &rx->pend[best]);
            else more = decode_burst(rx, &rx->pend[best]);
            rx->pend[best].used = more; rx->busy = 1;
            if (rx->tsc) { uint32_t dt = rx->tsc() - t0; if (dt > rx->dec_cyc_max) rx->dec_cyc_max = dt; }
        }
    }
}
