/* An FM channel with noise for the receiver tests, sample by sample at 48 kHz: the baseband frequency-modulates a
 * carrier, white noise is added for a given carrier-to-noise ratio in 12.5 kHz, the channel filter (+-5.8 kHz), the
 * discriminator, a 9 kHz low-pass. What a receiver gets at a weak signal is not white noise on its symbols: the
 * discriminator's noise rises with frequency, and below about 5 dB it clicks. Compare receivers with this, not with
 * noise added to the baseband (-n). The same model as the Python one the M17 figures were measured with.
 *
 *   fmchan_t ch; fmchan_init(&ch, cn_db, dev_hz, amp, seed);   dev_hz: the deviation a baseband value of amp stands for
 *   y = fmchan(&ch, x);                                        y: amp' = 5000 for dev_hz, delayed by 111 samples
 */
#ifndef FMCHAN_H
#define FMCHAN_H
#include <math.h>
#include <stdint.h>

#define FMCH_N1 161
#define FMCH_N2 63
typedef struct {
    double h1[FMCH_N1], h2[FMCH_N2], re[FMCH_N1], im[FMCH_N1], d[FMCH_N2];
    double ph, k, sg, pr, pi, out;
    int    i1, i2;
    uint32_t seed;
} fmchan_t;

static void fmch_fir(double *h, int n, double fc)            /* windowed sinc (Hamming), unity gain at 0 */
{
    double s = 0;
    int i;
    for (i = 0; i < n; i++) {
        double t = i - (n - 1) / 2.0, x = 2 * fc / 48000.0;
        h[i] = (t == 0 ? x : sin(M_PI * x * t) / (M_PI * t)) * (0.54 - 0.46 * cos(2 * M_PI * i / (n - 1)));
        s += h[i];
    }
    for (i = 0; i < n; i++) h[i] /= s;
}
static double fmch_gauss(fmchan_t *c)
{
    double u1, u2;
    c->seed = c->seed * 1664525u + 1013904223u; u1 = ((c->seed >> 8) + 1.0) / 16777217.0;
    c->seed = c->seed * 1664525u + 1013904223u; u2 = (c->seed >> 8) / 16777216.0;
    return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}
static void fmchan_init(fmchan_t *c, double cn_db, double dev_hz, double amp, uint32_t seed)
{
    int i;
    fmch_fir(c->h1, FMCH_N1, 5800); fmch_fir(c->h2, FMCH_N2, 9000);
    for (i = 0; i < FMCH_N1; i++) c->re[i] = c->im[i] = 0;
    for (i = 0; i < FMCH_N2; i++) c->d[i] = 0;
    c->ph = 0; c->k = 2 * M_PI * dev_hz / amp / 48000.0; c->out = 5000.0 * 48000.0 / (2 * M_PI * dev_hz);
    c->sg = pow(10, -cn_db / 20) * sqrt(48000.0 / 12500.0 / 2);
    c->pr = 1; c->pi = 0; c->i1 = c->i2 = 0; c->seed = seed * 2654435761u + 12345u;
}
static int16_t fmchan(fmchan_t *c, double x)
{
    double r = 0, q = 0, dr, y = 0;
    int i, j;
    c->ph += c->k * x;
    if (c->ph > M_PI) c->ph -= 2 * M_PI; else if (c->ph < -M_PI) c->ph += 2 * M_PI;
    c->re[c->i1] = cos(c->ph) + c->sg * fmch_gauss(c);
    c->im[c->i1] = sin(c->ph) + c->sg * fmch_gauss(c);
    for (i = 0, j = c->i1; i < FMCH_N1; i++) { r += c->h1[i] * c->re[j]; q += c->h1[i] * c->im[j]; if (--j < 0) j = FMCH_N1 - 1; }
    if (++c->i1 == FMCH_N1) c->i1 = 0;
    dr = atan2(q * c->pr - r * c->pi, r * c->pr + q * c->pi);      /* the angle from the last sample to this one */
    c->pr = r; c->pi = q;
    c->d[c->i2] = dr;
    for (i = 0, j = c->i2; i < FMCH_N2; i++) { y += c->h2[i] * c->d[j]; if (--j < 0) j = FMCH_N2 - 1; }
    if (++c->i2 == FMCH_N2) c->i2 = 0;
    y *= c->out;
    return (int16_t)(y > 32000 ? 32000 : y < -32000 ? -32000 : y);
}

/* a sender whose clock is off: rs_next gives the next sample of a stream read (1 + ppm / 1e6) times as fast, pulling
   input samples as it needs them */
typedef struct { double pos, step; double a, b; } rs_t;
__attribute__((unused)) static void rs_init(rs_t *r, double ppm) { r->pos = 2; r->step = 1 + ppm * 1e-6; r->a = r->b = 0; }
__attribute__((unused)) static int16_t rs_next(rs_t *r, int16_t (*pull)(void *), void *ctx)
{
    double v;
    while (r->pos >= 1.0) { r->a = r->b; r->b = pull(ctx); r->pos -= 1.0; }
    v = r->a + (r->b - r->a) * r->pos;
    r->pos += r->step;
    return (int16_t)v;
}
#endif
