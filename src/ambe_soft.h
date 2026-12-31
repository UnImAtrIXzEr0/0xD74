/*
 * The two Golay words of an AMBE+2 voice frame (DMR, NXDN, YSF V/D mode 1), decoded with the receiver's knowledge of how
 * sure each bit is. The vocoder's own decoder takes the bits as they are and corrects up to three in a word; in noise the
 * wrong bits are nearly always among the least sure ones, and knowing those corrects four and five.
 * (Chase's second algorithm: the AMBE_SOFT_T least sure bits are tried both ways, each try decoded as the vocoder
 * would, and the code word that contradicts the least sure knowledge wins.)
 */
#ifndef AMBE_SOFT_H
#define AMBE_SOFT_H
#include <stdint.h>

/* fr: the frame's rows as the vocoder takes them (row 0: 24 bits, row 1: 23). rel[r][x]: how sure fr[r][x] is, 0 = not at
   all. On return rows 0 and 1 hold the code words found, with as many of the received wrong bits left in (three a word at
   most) as the vocoder's decoder corrects and counts: its mute and smoothing go by that count. Returns the bits changed. */
int ambe_soft(char fr[4][24], const uint8_t rel[2][24]);

/* the same for an IMBE frame (P25): rows 0..3 Golay(23,12), rows 4..6 Hamming(15,11), as vocoder/imbe.c imbe_ecc takes
   them. Left in: three wrong bits a Golay word at most, one a Hamming word */
int imbe_soft(char fr[8][23], const uint8_t rel[7][23]);

/* how sure the two bits of a 4FSK symbol are, v in symbol steps (-3, -1, 1, 3): how far v lies from the threshold that
   decides each, 0 and +-2. Beyond AMBE_REL_CAP all are sure alike: FM noise comes in clicks, and a symbol far out is
   not surer than one on its level (measured: 0.75 is best, 2.0 loses most of the gain) */
#define AMBE_REL_CAP 0.75f
static inline void ambe_rel(float v, uint8_t *hi, uint8_t *lo)
{
    float av = v < 0 ? -v : v, l = av - 2.0f;
    if (l < 0) l = -l;
    *hi = (uint8_t)((av >= AMBE_REL_CAP ? AMBE_REL_CAP : av) * (255.0f / AMBE_REL_CAP));
    *lo = (uint8_t)((l >= AMBE_REL_CAP ? AMBE_REL_CAP : l) * (255.0f / AMBE_REL_CAP));
}

#endif
