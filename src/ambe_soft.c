/*
 * Soft-decision decoding of an AMBE+2 frame's Golay words, see ambe_soft.h.
 */
#include "ambe_soft.h"
#include "golay24.h"

#ifdef __TMS320C6X__
#define AS_COLD __attribute__((section(".ddrtext"), noinline))
#else
#define AS_COLD
#endif
#ifndef AMBE_SOFT_MAX
#define AMBE_SOFT_MAX 4
#endif
#ifndef AMBE_SOFT_T
#define AMBE_SOFT_T 3
#endif

static uint32_t rem23(uint32_t code)
{
    int i;
    for (i = 22; i >= 11; i--)
        if (code & (1u << i)) code ^= 0xC75u << (i - 11);
    return code & 0x7FF;
}
static int popc(uint32_t v) { int n = 0; while (v) { v &= v - 1; n++; } return n; }

/* the mask over the second word, from the first word's 12 data bits (as the vocoder: xombe fec/pn.c) */
static uint32_t pn_mask(uint32_t d0)
{
    uint32_t u = 16u * (d0 & 0xFFFu), mask = 0;
    int n;
    for (n = 0; n < 23; n++) {
        u = (173u * u + 13849u) & 0xFFFFu;
        mask = (mask << 1) | ((u >> 15) & 1u);
    }
    return mask;
}

/* one word of n bits (24: Golay(23,12) and a parity bit as bit 0; 23: without). r: as received; rel[x]: how sure bit x is.
   Returns the code word that costs the least */
AS_COLD static uint32_t chase(uint32_t r, const uint8_t *rel, int n)
{
    int pos[AMBE_SOFT_T], i, k, m;
    uint32_t best = r, used = 0;
    int best_cost = 0x7FFFFFFF;
    for (k = 0; k < AMBE_SOFT_T; k++) {                 /* the least sure bits */
        int bi = 0, bv = 0x7FFFFFFF;
        for (i = 0; i < n; i++) if (!(used & (1u << i)) && rel[i] < bv) { bv = rel[i]; bi = i; }
        pos[k] = bi; used |= 1u << bi;
    }
    for (m = 0; m < (1 << AMBE_SOFT_T); m++) {
        uint32_t t = r, c;
        int e = 0, cost = 0;
        for (k = 0; k < AMBE_SOFT_T; k++) if (m & (1 << k)) t ^= 1u << pos[k];
        if (n == 24) {
            c = golay24_data(t, &e);
            c = c << 11 | rem23(c << 11);
            c = c << 1 | (uint32_t)(popc(c) & 1);
        } else {
            c = golay24_data(t << 1, &e);
            c = c << 11 | rem23(c << 11);
        }
        t = c ^ r;
        for (i = 0; t; i++, t >>= 1) if (t & 1u) cost += rel[i];
        if (cost < best_cost) { best_cost = cost; best = c; }
    }
    return best;
}

/* the word to hand on: c, with up to three of the bits the receiver had wrong left wrong (the least sure of them, which
   the vocoder's decoder then corrects to c and counts) */
AS_COLD static uint32_t hand_on(uint32_t c, uint32_t r, const uint8_t *rel, int n)
{
    uint32_t d = c ^ r, out = c;
    int k, i;
    /* more wrong bits than AMBE_SOFT_MAX in the first word: on a signal that is rare, on noise the rule. The parity bit
       goes on wrong, and the vocoder calls the frame bad as it would have */
    if (n == 24 && popc(d) > AMBE_SOFT_MAX) out ^= 1u;
    if (n == 24) d &= ~1u;                              /* the parity bit is not among the 23 it corrects */
    for (k = 0; k < 3 && d; k++) {
        int bi = 0, bv = 0x7FFFFFFF;
        for (i = 0; i < n; i++) if ((d & (1u << i)) && rel[i] < bv) { bv = rel[i]; bi = i; }
        out ^= 1u << bi; d &= ~(1u << bi);
    }
    return out;
}

AS_COLD int ambe_soft(char fr[4][24], const uint8_t rel[2][24])
{
    uint32_t r0 = 0, r1 = 0, c0, c1, o0, o1, pn;
    int i, changed;
    for (i = 23; i >= 0; i--) r0 = r0 << 1 | (uint32_t)(fr[0][i] & 1);
    for (i = 22; i >= 0; i--) r1 = r1 << 1 | (uint32_t)(fr[1][i] & 1);
    c0 = chase(r0, rel[0], 24);
    pn = pn_mask(c0 >> 12);
    c1 = chase(r1 ^ pn, rel[1], 23);
    o0 = hand_on(c0, r0, rel[0], 24);
    o1 = hand_on(c1, r1 ^ pn, rel[1], 23) ^ pn;
    changed = popc(o0 ^ r0) + popc(o1 ^ r1);
    for (i = 0; i < 24; i++) fr[0][i] = (char)((o0 >> i) & 1);
    for (i = 0; i < 23; i++) fr[1][i] = (char)((o1 >> i) & 1);
    return changed;
}

/* ---- IMBE (P25, YSF voice FR): four Golay(23,12) words, three Hamming(15,11) words, the first word's data masks the rest ---- */

static const uint16_t ham_rows[4] = { 0x7f08, 0x78e4, 0x66d2, 0x55b1 };      /* as vocoder/imbe.c */
static uint32_t ham_fix(uint32_t w)
{
    unsigned s = 0, c;
    int i, j;
    for (i = 0; i < 4; i++) s |= (unsigned)(popc(w & ham_rows[i]) & 1) << (3 - i);
    for (j = 0; s && j < 15; j++) {
        for (c = 0, i = 0; i < 4; i++) c |= ((ham_rows[i] >> j) & 1u) << (3 - i);
        if (c == s) return w ^ (1u << j);
    }
    return w;
}
/* a Hamming word: the least sure bits tried both ways, as chase() */
AS_COLD static uint32_t chase_ham(uint32_t r, const uint8_t *rel)
{
    int pos[AMBE_SOFT_T], i, k, m;
    uint32_t best = r, used = 0;
    int best_cost = 0x7FFFFFFF;
    for (k = 0; k < AMBE_SOFT_T; k++) {
        int bi = 0, bv = 0x7FFFFFFF;
        for (i = 0; i < 15; i++) if (!(used & (1u << i)) && rel[i] < bv) { bv = rel[i]; bi = i; }
        pos[k] = bi; used |= 1u << bi;
    }
    for (m = 0; m < (1 << AMBE_SOFT_T); m++) {
        uint32_t t = r, c;
        int cost = 0;
        for (k = 0; k < AMBE_SOFT_T; k++) if (m & (1 << k)) t ^= 1u << pos[k];
        c = ham_fix(t);
        t = c ^ r;
        for (i = 0; t; i++, t >>= 1) if (t & 1u) cost += rel[i];
        if (cost < best_cost) { best_cost = cost; best = c; }
    }
    return best;
}
/* c with up to keep of the bits the receiver had wrong left wrong, the least sure first */
AS_COLD static uint32_t hand_on_n(uint32_t c, uint32_t r, const uint8_t *rel, int n, int keep)
{
    uint32_t d = c ^ r, out = c;
    int k, i;
    for (k = 0; k < keep && d; k++) {
        int bi = 0, bv = 0x7FFFFFFF;
        for (i = 0; i < n; i++) if ((d & (1u << i)) && rel[i] < bv) { bv = rel[i]; bi = i; }
        out ^= 1u << bi; d &= ~(1u << bi);
    }
    return out;
}

AS_COLD int imbe_soft(char fr[8][23], const uint8_t rel[7][23])
{
    uint32_t r[7], c[7], mask[7], pn;
    int i, j, changed = 0;
    for (i = 0; i < 7; i++) {
        r[i] = 0;
        for (j = (i < 4 ? 22 : 14); j >= 0; j--) r[i] = r[i] << 1 | (uint32_t)(fr[i][j] & 1);
    }
    c[0] = chase(r[0], rel[0], 23);
    mask[0] = 0;
    pn = (16u * (c[0] >> 11)) & 0xFFFFu;
    for (i = 1; i < 7; i++) {
        mask[i] = 0;
        for (j = (i < 4 ? 22 : 14); j >= 0; j--) {
            pn = (173u * pn + 13849u) & 0xFFFFu;
            mask[i] |= (pn >> 15) << j;
        }
    }
    for (i = 1; i < 4; i++) c[i] = chase(r[i] ^ mask[i], rel[i], 23);
    for (i = 4; i < 7; i++) c[i] = chase_ham(r[i] ^ mask[i], rel[i]);
    for (i = 0; i < 7; i++) {
        int n = i < 4 ? 23 : 15;
        uint32_t o = hand_on_n(c[i], r[i] ^ mask[i], rel[i], n, i < 4 ? 3 : 1) ^ mask[i];
        changed += popc(o ^ r[i]);
        for (j = 0; j < n; j++) fr[i][j] = (char)((o >> j) & 1);
    }
    return changed;
}
