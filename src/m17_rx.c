/*
 * M17 receiver, see m17_rx.h.
 */
#include "m17_rx.h"
#include "k5.h"

#ifdef __TMS320C6X__
#define M17_COLD __attribute__((section(".ddrtext"), noinline))
#else
#define M17_COLD
#endif


#define FRAME_SAMPLES (M17_SYMS * DMR_SPS)   /* 1920 = 40 ms */
#define FLY_MAX     6                         /* M17_LOST_SAMPLES */
#define FLY_LATE    400                      /* samples after its sync a frame can still be started: the LSF's result takes 11 blocks */
#define PKT_LATE    1200                     /* a packet's: nothing else starts it, and the samples are kept that long (DMR_RB) */
#ifndef GRID_ON
#define GRID_ON     8                        /* samples around where a frame is due: a sync word further off is not that
                                                frame's (noise where it was lost: the frame was read a symbol off) */
#endif
#define FLY_C2      0.45f                    /* a flywheel frame gives way to a real sync on the grid */
#define AVG_MAX     12                       /* frames in the level average */
/* a stream frame is noise when the Viterbi decoder had to go against its soft bits by more than this (sum over the
   bits it flipped, 2 K5_ERASE for one that was certain). PC simulation, FM channel, C/N in 12.5 kHz: frames received
   right are below 128 in 99 % at 5 dB and below 190 at 4 dB; the noise of a fade is above 170 in 99 %, its middle at
   340. At 150 a tenth of the right frames at 4 dB were dropped, at 190 the noise in a fade is played too often */
#define M17_METRIC_MAX 170
/* nor is it one when its soft bits are doubtful as a whole (a carrier without modulation, another station's preamble at
   the old levels, the silence between two: 777 and up; frames received right at 4 dB: up to 725). 168: the 24 punctured
   bits */
#define M17_COST_MAX   (168 + 740)
#define M17_COST_MAX_L (168 + 600)           /* and its LICH was unreadable: half silence, half a preamble gets 700 */
/* the same for a packet frame, with its 368 coded bits to a stream frame's 272, 52 punctured ones to its 24 */
#define M17_METRIC_PKT 200
#define M17_COST_PKT   (364 + 1000)
#define M17_METRIC_END 80                    /* the end flag of a doubtful frame ends nothing (the time limit does) */
#define SYNC_THR    0.90f                    /* 8-symbol pattern: frames are validated by CRC / Golay anyway */
#define PRE_MIN     0.85f                    /* >= 7 of 8 preamble symbols */

/* The frame clock of a call. A sync word's own timing is good to a sample or two at 5 dB C/N, and a frame read that far
   off is lost (PC: with the timing known 99.0 % of the frames at 5 dB, with each sync word's own 97.7 %). The frames of
   a call follow each other every 40 ms of the sender's clock, so their sync words are measurements of one line: where
   the next is due (m->expect + m->tfr) and how far the sender's clock runs off ours (m->trate, samples per frame; the
   specification allows +-100 ppm on each side, 0.4 samples). TRK_A and TRK_B: the share of a sync word's deviation that
   goes into the place and into the rate; the first ones count as an average. A deviation beyond TRK_CLIP is noise's. */
#define TRK_A    0.25f
#define TRK_B    0.03f
#define TRK_CLIP 3.0f
static int near_int(float p) { return (int)(p + (p >= 0 ? 0.5f : -0.5f)); }

static signed char lsf_sym[M17_SYNC_SYMS], pkt_sym[M17_SYNC_SYMS];
#define PKT_FIT     0.80f                    /* a packet frame's sync word is there: the fit's share of the variance */

/* ---------------- levels / timing ---------------- */
static float pat_fit(m17_rx_t *m, uint32_t ts, const signed char *pat, float *g, float *c)
{
    float sy = 0, ss = 0, s1 = 0, y1 = 0, yy = 0, nn = (float)M17_SYNC_SYMS, den, cov, vy;
    int k;
    for (k = 0; k < M17_SYNC_SYMS; k++) {
        float v = DMR_YAT(m->fe, ts - (uint32_t)(M17_SYNC_SYMS - 1 - k) * DMR_SPS), s = (float)pat[k];
        sy += s * v; ss += s * s; s1 += s; y1 += v; yy += v * v;
    }
    den = nn * ss - s1 * s1; cov = nn * sy - s1 * y1; vy = nn * yy - y1 * y1;
    if (den <= 0 || vy <= 0) { *g = 0; *c = 0; return 0; }
    *g = cov / den; *c = (y1 - *g * s1) / nn;
    return cov * cov / (den * vy);
}

static float sync_fit(m17_rx_t *m, uint32_t ts, float *g, float *c) { return pat_fit(m, ts, lsf_sym, g, c); }

/* the next frame of a packet, due at m->expect: its sync word there (a sample to either side) gives timing and levels, if
   it is one at the call's polarity and about its level; else the grid and the levels of the frames before */
M17_COLD static void pkt_frame(m17_rx_t *m)
{
    float best = -1, g = 0, c = 0, r;
    int d, best_d = 0;
    for (d = -1; d <= 1; d++) {
        float gg, cc, q = pat_fit(m, m->expect + (uint32_t)d, pkt_sym, &gg, &cc);
        if (q > best) { best = q; best_d = d; g = gg; c = cc; }
    }
    r = m->ag != 0.0f ? g / m->ag : 0.0f;
    m->real = best >= PKT_FIT && r > 0.5f && r < 2.0f;
    if (m->real) { m->ts = m->expect + (uint32_t)best_d; m->g = g; m->c = c; }
    else { m->ts = m->expect; m->g = m->ag; m->c = m->ac; }
}

/* preamble (+3 -3 ... ending -3) right before an LSF sync, in the LSF-fit's units: the share of its last 8 symbols that
   are outer (|u| > 1.5) with the expected sign */
M17_COLD static float pre_score(m17_rx_t *m, uint32_t ts, float g, float c)
{
    float pre = 0;
    int k;
    for (k = 0; k < 8; k++) {
        float u = (DMR_YAT(m->fe, ts - 80u - (uint32_t)(7 - k) * DMR_SPS) - c) / g;
        if (((k & 1) ? -u : u) > 1.5f) pre += 1.0f;
    }
    return pre / 8.0f;
}

M17_COLD static int start_frame(m17_rx_t *m, uint32_t t)
{
    float best = -1, g = 0, c = 0;
    int d, best_d = 0;
    for (d = -1; d <= 1; d++) {
        float gg, cc, q = sync_fit(m, t + (uint32_t)d, &gg, &cc);
        if (q > best) { best = q; best_d = d; g = gg; c = cc; }
    }
    if (g == 0.0f) return 0;
    m->ts = t + (uint32_t)best_d; m->g = g; m->c = c;
    m->pre = pre_score(m, m->ts, g, c);
    if (m->fly_ok && m->in_call && !m->pkt) {
        float err = (float)(int32_t)(m->ts - m->expect) - m->tfr;
        if (!m->tn || m->bad_run >= 2) { m->tfr = 0; m->tn = 1; }      /* two frames unread: perhaps not where we think */
        else if (err > -(float)GRID_ON && err < (float)GRID_ON) {
            float a = 1.0f / (float)(m->tn + 1), p;
            int ip;
            if (a < TRK_A) a = TRK_A;
            if (err > TRK_CLIP) err = TRK_CLIP; else if (err < -TRK_CLIP) err = -TRK_CLIP;
            p = m->tfr + a * err;
            if (m->tn >= 3) m->trate += TRK_B * err;
            ip = near_int(p);
            m->ts = m->expect + (uint32_t)ip; m->tfr = p - (float)ip;
            if (m->tn < 100) m->tn++;
        }
    } else { m->tfr = 0; m->trate = 0; m->tn = 1; }                    /* no call, or a packet (pkt_frame): this one's own */
    m->nsym = 0; m->active = 1; m->real = 1; m->apk = 0;
    return 1;
}

/* a sync off the running call's grid: another transmission's LSF, by its polarity, its level (the inner symbols of the
   payload make the same pattern, at a third of it) and the preamble before it? Only once frames are missing: the
   payload of a good call looks like all that now and then (once in 30 s), and a preamble alone takes 40 ms */
M17_COLD static int new_lsf(m17_rx_t *m, uint32_t t)
{
    float g, c, q;
    /* (a packet's frames all begin on the grid alone: there only one that could not be read counts) */
    if (m->pkt ? !m->bad_run : !m->fly_run && !m->bad_run) return 0;
    sync_fit(m, t, &g, &c);
    if (!m->pol || g * (float)m->pol <= 0) return 0;
    q = g / m->ag;                                   /* (m->ag has the polarity too) */
    return q > 0.45f && q < 3.5f && pre_score(m, t, g, c) >= PRE_MIN;
}

M17_COLD static void on_sync(void *ctx, uint32_t t, int sign, float c2)
{
    m17_rx_t *m = (m17_rx_t *)ctx;
    int32_t de = 0;
    (void)sign;
    m->n_sync++;
    if (m->ready) return;
    /* the grid: the frame being collected, or where the next one is due (m17_rx_block). Off it, a chance match in the
       payload would take over from a frame whose own sync was lost */
    if (m->fly_ok) {
        de = (int32_t)(t - m->expect);
        if (!m->active && de > FLY_LATE) { m->fly_ok = 0; m->pkt = 0; de = 0; }    /* long past, m17_rx_block has not run since */
    }
    if (de < -GRID_ON || de > GRID_ON) {
        if (!new_lsf(m, t)) return;
        m->fly_ok = 0; m->active = 0; m->pkt = 0;
    } else if (m->pkt && m->fly_ok) return;                       /* a packet's frames have another sync word (pkt_frame) */
    if (m->active && c2 <= m->start_c2) return;
    if (start_frame(m, t)) {
        de = (int32_t)(m->ts - m->expect);
        m->start_c2 = c2;
        m->on_grid = m->fly_ok && de > -GRID_ON && de < GRID_ON;
        if (m->on_grid) m->fly_run = 0;
    }
}

/* (with our other code behind the codecs, link.cmd: in .text its size would say where they lie, and they are placed so
   that no call in a loop shares its lines in the instruction cache with its callee, tools/l1p_check.py) */
M17_COLD void m17_rx_block(m17_rx_t *m)
{
    dmr_rx_t *fe = m->fe;
    if (m->active) {
        while (m->nsym < M17_PLD_SYMS) {
            /* the sender's symbols fall between our samples (m->tfr) and its clock runs on through the frame (m->trate):
               the value there, on the line through the two samples around it */
            float dr = m->tfr + m->trate * (float)(m->nsym + 1) * (1.0f / (float)M17_SYMS), fr, v0;
            int id = (int)dr;
            uint32_t tt;
            if ((float)id > dr) id--;
            fr = dr - (float)id;
            tt = m->ts + (uint32_t)(m->nsym + 1) * DMR_SPS + (uint32_t)id;
            if ((int32_t)(fe->t - 2 - tt) < 0) break;
            v0 = DMR_YAT(fe, tt);
            m->sv[m->nsym++] = v0 + fr * (DMR_YAT(fe, tt + 1) - v0);
        }
        if (m->nsym == M17_PLD_SYMS) {
            m->active = 0; m->ready = 1; m->ready_ts = m->ts;
            if (m->fly_ok) {                         /* the previous frame's result may have come after this one's sync */
                int32_t de = (int32_t)(m->ts - m->expect);
                if (de > -GRID_ON && de < GRID_ON) { if (!m->on_grid) m->fly_run = 0; m->on_grid = 1; }
            }
            m->fg = m->g; m->fc = m->c; m->fpre = m->pre; m->fgrid = m->on_grid; m->fpk = m->apk;
            /* a stream sync word of the call, where its frames are due: received, whatever its payload turns out to be */
            if (m->real && m->on_grid && m->in_call && m->pol && (m->pkt || (m->g > 0) != (m->pol > 0))) m->last_rx_t = fe->t;
            /* in a call the next one follows, whatever this one turns out to be: its result may come after the next sync */
            if (m->in_call && m->on_grid) {
                if (m->pkt) m->expect += FRAME_SAMPLES;
                else {                               /* a frame of the sender's clock after this one */
                    float p = m->tfr + m->trate;
                    int ip = near_int(p);
                    m->expect = m->ts + FRAME_SAMPLES + (uint32_t)ip; m->tfr = p - (float)ip;
                }
                m->fly_ok = 1;
            }
        }
    } else if (!m->ready && m->fly_ok && (int32_t)(fe->t - (m->expect + 12)) >= 0) {
        /* no sync where a frame is due: it is there all the same, with the levels of the frames before */
        if (m->fly_run >= FLY_MAX || (int32_t)(fe->t - m->expect) > (m->pkt ? PKT_LATE : FLY_LATE)) { m->fly_ok = 0; m->pkt = 0; }
        else {
            m->ts = m->expect; m->g = -m->ag; m->c = m->ac; m->pre = 0; m->real = 0; m->apk = m->pkt;
            if (m->pkt) pkt_frame(m);
            m->nsym = 0; m->active = 1;
            m->start_c2 = FLY_C2; m->on_grid = 1; m->fly_run++; m->n_fly++;
        }
    }
}

/* ---------------- decode ---------------- */
/* The two bits of a symbol (levels -3 -1 +1 +3) as the decoder's soft values. Each bit turns over where two levels
   meet, the first at 0, the second at +-2, and the levels to either side are 2 apart in both cases: the same slope for
   both, certain one level's worth away. (The first bit had half the slope: it counted half as much as the second for
   the same noise. PC, FM channel with noise, 5 dB C/N: 97.7 instead of 96.6 % of the frames without the limits below.) */
static void sym_soft(float v, uint8_t *hi, uint8_t *lo)
{
    float a = v < 0 ? -v : v;
    float h = (float)K5_ERASE * (1.0f - v);
    float l = (float)K5_ERASE * (1.0f + (a - 2.0f));
    *hi = (uint8_t)(h <= 0 ? 0 : h >= (float)K5_Q ? K5_Q : (int)(h + 0.5f));
    *lo = (uint8_t)(l <= 0 ? 0 : l >= (float)K5_Q ? K5_Q : (int)(l + 0.5f));
}

static uint8_t db[244];
#ifndef M17_VIT_CHUNK
#define M17_VIT_CHUNK 32         /* Viterbi steps per DSP block (~25k cycles measured-scale: 780/step one-shot) */
#endif

static void bits_to_bytes(const uint8_t *bits, int n, uint8_t *out)
{
    int i;
    for (i = 0; i < n / 8; i++) out[i] = 0;
    for (i = 0; i < n; i++) if (bits[i]) out[i >> 3] |= (uint8_t)(0x80 >> (i & 7));
}

static void str_end(m17_rx_t *m)
{
    m->in_call = 0; m->fly_ok = 0; m->lich_mask = 0; m->pkt = 0;
    m->n_end++;
    if (m->call_cb) m->call_cb(m->ctx, 2, m->src, m->dst, 0);
}

static void set_caller(m17_rx_t *m, const uint8_t *call)
{
    int i;
    for (i = 0; i < 6; i++) m->caller[i] = call[i];
    m17_call_decode(m->caller, m->src);
}

/* the originator in an LSF's Extended Callsign Data (field 1), 0 if none: gateways send it empty at times, too. A callsign
   is a number below 40^9 (0xEE6B28000000), what is above are broadcast, hash and reserved addresses */
M17_COLD static const uint8_t *ecd_caller(const m17_lsf_t *l)
{
    const uint8_t *c = l->meta;
    if (!m17_type_ecd((unsigned)(l->type[0] << 8 | l->type[1]))) return 0;
    if (!(c[0] | c[1] | c[2] | c[3] | c[4] | c[5])) return 0;
    return ((uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]) < 0xEE6B28u ? c : 0;
}

static int differ(const uint8_t *a, const uint8_t *b)       /* two callsigns */
{
    int i;
    for (i = 0; i < 6; i++) if (a[i] != b[i]) return 1;
    return 0;
}

/* not to be played: what the TYPE says (m17_type_mute), 3 = another Channel Access Number than the one asked for */
static int call_mute(const m17_rx_t *m, unsigned type)
{
    int mu = m17_type_mute(type);
    return !mu && m->can_flt && m17_type_can(type) != (unsigned)(m->can_flt - 1) ? 3 : mu;
}

/* Text Data in an LSF's META field: a control byte (high half: the blocks of the whole text as a bit map 1, 3, 7 or 15; low
   half: this block's bit) and 13 bytes, the last block filled up with spaces. "Any received Control Byte is OR-ed
   together by the receiving station, and once the most significant and least significant four bits are the same, a
   complete message has been received." Told once per call: the text is not expected to change within one */
M17_COLD static void meta_text(m17_rx_t *m, const m17_lsf_t *l)
{
    unsigned c = l->meta[0], want = c >> 4, part = c & 15u;
    int i, k;
    if (!m17_type_text((unsigned)(l->type[0] << 8 | l->type[1])) || !c || m->text_done) return;
    if ((want != 1 && want != 3 && want != 7 && want != 15) || !(part & want) || (part & (part - 1))) return;
    if (want != m->text_want) { m->text_want = (uint8_t)want; m->text_have = 0; }
    k = part == 1 ? 0 : part == 2 ? 1 : part == 4 ? 2 : 3;
    for (i = 0; i < 13; i++) m->text[13 * k + i] = (char)l->meta[1 + i];
    m->text_have |= (uint8_t)part;
    if (m->text_have != want) return;
    k = want == 1 ? 13 : want == 3 ? 26 : want == 7 ? 39 : 52;
    while (k > 0 && (m->text[k - 1] == ' ' || !m->text[k - 1])) k--;
    m->text[k] = 0;
    m->text_done = 1;
    if (k && m->call_cb) m->call_cb(m->ctx, 4, m->src, m->dst, (uint16_t)(l->type[0] << 8 | l->type[1]));
}

#define M17_POS_EVERY (250u * M17_SYMS * DMR_SPS)   /* (samples) between two positions told: 250 frames, 10 s */
M17_COLD static void meta_pos(m17_rx_t *m, const m17_lsf_t *l)
{
    int i, same = 1;
    if (!m17_type_gnss((unsigned)(l->type[0] << 8 | l->type[1])) || !(l->meta[1] & 0x80)) return;   /* validity: latitude and longitude */
    for (i = 0; i < 6; i++) if (m->pos[i] != l->meta[3 + i]) same = 0;
    if (m->pos_told && (same || m->fe->t - m->pos_t < M17_POS_EVERY)) return;
    for (i = 0; i < 6; i++) m->pos[i] = l->meta[3 + i];
    m->pos_told = 1; m->pos_t = m->fe->t;
    if (m->call_cb) m->call_cb(m->ctx, 5, m->src, m->dst, (uint16_t)(l->type[0] << 8 | l->type[1]));
}

M17_COLD static void set_call(m17_rx_t *m, int kind)
{
    uint16_t type = (uint16_t)(m->lsf.type[0] << 8 | m->lsf.type[1]);
    const uint8_t *e = ecd_caller(&m->lsf);
    m->ecd = e != 0;
    set_caller(m, e ? e : m->lsf.src);
    m17_call_decode(m->lsf.dst, m->dst);
    m->in_call = 1;
    m->mute = call_mute(m, type);
    m->lich_mask = 0;                               /* chunks of an earlier call: not into this one's LSF */
    m->pkt = 0; m->text_want = m->text_have = m->text_done = 0;
    m->pos_told = 0;
    if (kind == 1) m->n_late++;
    if (m->call_cb) m->call_cb(m->ctx, kind, m->src, m->dst, type);
    meta_text(m, &m->lsf);
    meta_pos(m, &m->lsf);
}

/* the running call's frames carry another LSF: its end and the next one's LSF were lost, or the pause was too short for
   the time limits. The same call stays as its LSF said, with one exception: muted, but voice after all */
M17_COLD static int other_call(const m17_rx_t *m, const m17_lsf_t *l)
{
    const uint8_t *e = ecd_caller(l);
    if (differ(l->src, m->lsf.src) || differ(l->dst, m->lsf.dst)) return 1;
    if (e && m->ecd && differ(e, m->caller)) return 1;      /* the next station over the same repeater */
    return m->mute && !call_mute(m, (unsigned)(l->type[0] << 8 | l->type[1]));
}

/* stage 0: frame type, soft bits, derandomize, deinterleave, LICH */
M17_COLD static void service_frame(m17_rx_t *m)
{
    float gn, cn, ig;
    int k, lsf, pk;
    m->ready = 0;
    if ((m->fe->t - m->last_rx_t) > M17_LOST_SAMPLES) { m->in_call = 0; m->lich_mask = 0; m->pkt = 0; }
    if (!m->fgrid && m->fly_ok) {                   /* the previous frame's result may have come after this sync */
        int32_t de = (int32_t)(m->ready_ts - m->expect);
        if (de > -GRID_ON && de < GRID_ON) { m->fgrid = 1; m->fly_run = 0; }
    }
    pk = m->pkt && m->fpk;                          /* (its levels are the packet sync word's: as an LSF's, not negated) */
    if (m->fpk && !pk) { m->stage = 0; m->n_drop++; return; }   /* what follows a packet that is over: its EOT */
    if (pk) lsf = 0;
    else if (m->pol) lsf = (m->fg > 0) == (m->pol > 0);
    else lsf = m->fpre >= PRE_MIN;
    /* where a frame of the running call is due, an LSF's sync word without the preamble an LSF follows ("only one LSF
       Sync Burst may be present, and it shall immediately follow the Preamble") is that frame's, misread: the stream
       frame, at the levels of the frames before */
    if (lsf && m->pol && m->fgrid && m->in_call && m->fpre < PRE_MIN) { lsf = 0; m->fg = -m->ag; m->fc = m->ac; }
    m->kind = pk ? 2 : lsf ? 0 : 1;
    gn = lsf || pk ? m->fg : -m->fg; cn = m->fc;
    if (!lsf && m->fgrid && m->an && m->bad_run < 2) {   /* two bad frames: perhaps another station's levels by now */
        float a = 1.0f / (float)(m->an + 1);
        gn = m->ag + a * (gn - m->ag); cn = m->ac + a * (cn - m->ac);
    } else m->an = 0;
    m->ug = gn; m->uc = cn;
    ig = 1.0f / gn;
    for (k = 0; k < M17_PLD_SYMS; k++) {
        uint8_t hi, lo;
        sym_soft((m->sv[k] - cn) * ig, &hi, &lo);
        if (m17_rand_bit(2 * k)) hi = (uint8_t)(K5_Q - hi);
        if (m17_rand_bit(2 * k + 1)) lo = (uint8_t)(K5_Q - lo);
        m->t3[m17_intrl(2 * k)] = hi;
        m->t3[m17_intrl(2 * k + 1)] = lo;
    }
    m->stage = 1;
    if (m->kind == 1) {
        uint8_t hb[96], l6[6];
        int errs = 0, cnt;
        m->n_str++;
        for (k = 0; k < 96; k++) hb[k] = (uint8_t)(m->t3[k] > K5_ERASE);
        cnt = m17_lich_decode(hb, l6, &errs);
        m->lich_cnt = cnt;
        if (cnt < 0) {
            m->n_lich_bad++;
            if (!(m->fgrid && m->in_call)) { m->stage = 0; m->n_drop++; return; }   /* not a stream frame */
            return;
        }
        m->n_lich_ok++;
        /* collect the chunk even when doubtful: the rebuilt LSF must still pass its CRC-16 */
        for (k = 0; k < 5; k++) m->lich_buf[cnt * 5 + k] = l6[k];
        m->lich_mask |= 1 << cnt;
        if (m->lich_mask == 0x3F) {
            /* a bad CRC keeps the chunks: the next one replaces its old version, so the last six are tried at every
               frame. Emptied, the buffer filled at the same phase each time, and with META changing every superframe
               (position, text) every try mixed two LSFs: silence until the end of the call */
            m17_lsf_t *l = (m17_lsf_t *)m->lich_buf;
            if (m17_lsf_crc_ok(l)) {
                m->lich_mask = 0;
                if (!m->in_call || other_call(m, l)) { m->lsf = *l; m->pol = m->fg > 0 ? -1 : 1; set_call(m, 1); }
                else if (m17_type_text((unsigned)(l->type[0] << 8 | l->type[1]))) meta_text(m, l);
                else if (m17_type_gnss((unsigned)(l->type[0] << 8 | l->type[1]))) meta_pos(m, l);
                else if (!m->ecd && ecd_caller(l)) {   /* a gateway sends text or a position in turn with it */
                    int nw = differ(ecd_caller(l), m->caller);
                    set_caller(m, ecd_caller(l)); m->ecd = 1;
                    if (nw && m->call_cb) m->call_cb(m->ctx, 3, m->src, m->dst, (uint16_t)(m->lsf.type[0] << 8 | m->lsf.type[1]));
                }
            }
        }
        if (!m->in_call && errs > 2) { m->stage = 0; m->n_drop++; return; }   /* random words pass 4 Golay checks
                                                                                ~9% of the time: no Viterbi/polarity */
        if (!m->pol) m->pol = m->fg > 0 ? -1 : 1;        /* stream sync = negated LSF pattern */
    }
}

/* stage 1: depuncture, start the Viterbi */
M17_COLD static void service_vit_start(m17_rx_t *m)
{
    int i, k = 0;
    if (m->kind == 0) {
        for (i = 0; i < 488; i++) m->cs[i] = m17_p1(i) ? m->t3[k++] : K5_ERASE;
        k5_begin(&m->vit, 244);
    } else if (m->kind == 2) {
        for (i = 0; i < 420; i++) m->cs[i] = m17_p3(i) ? m->t3[k++] : K5_ERASE;
        for (i = 0, k = 0; i < 420; i++) k += m->cs[i] < K5_ERASE ? m->cs[i] : K5_Q - m->cs[i];
        m->floor = k;
        k5_begin(&m->vit, 210);
    } else {
        for (i = 0; i < 296; i++) m->cs[i] = m17_p2(i) ? m->t3[96 + k++] : K5_ERASE;
        for (i = 0, k = 0; i < 296; i++) k += m->cs[i] < K5_ERASE ? m->cs[i] : K5_Q - m->cs[i];
        m->floor = k;                                /* the path metric if no bit had to be flipped */
        k5_begin(&m->vit, 148);
    }
}

/* a decoded frame: the next one is due 40 ms after it, with its levels */
static void good_frame(m17_rx_t *m)
{
    uint32_t nx = m->ready_ts + FRAME_SAMPLES;
    m->last_ok_t = m->last_rx_t = m->fe->t;
    /* a stream frame of a call on its grid: the frame clock (start_frame) says where the next is due. Else this frame
       does, unless the grid is a frame further already */
    if (!(m->kind == 1 && m->fly_ok && (int32_t)(m->expect - nx) > -100) && (!m->fly_ok || (int32_t)(m->expect - nx) < 100)) {
        m->expect = nx; m->tfr = 0;
        if (m->kind == 0) { m->trate = 0; m->tn = 1; }
    }
    m->fly_ok = 1;
    m->ag = m->ug; m->ac = m->uc; m->bad_run = 0; m->fly_run = 0;
    if (m->an < AVG_MAX - 1) m->an++;
}

/* stage 3: traceback; LSF: CRC; stream: frame number + 2 Codec2 frames */
M17_COLD static void service_viterbi(m17_rx_t *m)
{
    if (m->kind == 0) {
        m17_lsf_t l;
        k5_end(&m->vit, db, 240);
        bits_to_bytes(db, 240, (uint8_t *)&l);
        if (!m17_lsf_crc_ok(&l)) { m->n_lsf_bad++; return; }      /* the running call's LSF stays */
        m->lsf = l;
        m->n_lsf_ok++;
        m->pol = m->fg > 0 ? 1 : -1;
        good_frame(m);
        set_call(m, 0);
        if (m17_type_packet((unsigned)(l.type[0] << 8 | l.type[1])) && m->pkt_buf) {
            m->pkt = 1; m->pkt_n = 0; m->pkt_len = 0; m->pkt_crc = 0xFFFF;
            m->active = 0;                           /* begun on a chance sync word in the first frame while this LSF was decoded */
        }
    } else if (m->kind == 2) {
        /* a packet frame has no check of its own: the packet's CRC is one for all of them. What the decoder had to
           correct only says whether timing and levels may follow this frame */
        uint8_t pl[M17_PKT_CHUNK + 1];
        int cost = k5_end(&m->vit, db, 206), n, last;
        if (!m->pkt) return;                         /* given up meanwhile */
        db[206] = db[207] = 0;
        m->metric = cost - m->floor;
        if (m->metric <= M17_METRIC_PKT && cost <= M17_COST_PKT) good_frame(m);
        else { m->n_bad++; m->bad_run++; }
        bits_to_bytes(db, 208, pl);
        last = pl[M17_PKT_CHUNK] >> 7; n = pl[M17_PKT_CHUNK] >> 2 & 31;
        if (last ? n < 1 || n > M17_PKT_CHUNK : n != m->pkt_n) { m->pkt = 0; m->n_pkt_bad++; return; }
        if (!last) n = M17_PKT_CHUNK;
        m->pkt_crc = m17_crc_more(m->pkt_crc, pl, n);
        for (cost = 0; cost < n && m->pkt_len + cost < m->pkt_max; cost++) m->pkt_buf[m->pkt_len + cost] = pl[cost];
        m->pkt_len += n; m->pkt_n++;
        if (!last) return;
        /* "A packet whose last frame (EOF bit set) has been received and whose CRC is correct is complete, whether or not
           the End of Transmission marker is received" */
        if (m->pkt_crc || m->pkt_len < 3) m->n_pkt_bad++;
        else {
            m->n_pkt_ok++;
            n = m->pkt_len - 2;
            if (m->pkt_cb) m->pkt_cb(m->ctx, m->pkt_buf, n < m->pkt_max ? n : m->pkt_max, n);
        }
        str_end(m);
    } else {
        uint8_t pl[18];
        int cost = k5_end(&m->vit, db, 144);
        m->metric = cost - m->floor;
        if (m->metric > M17_METRIC_MAX || cost > (m->lich_cnt < 0 ? M17_COST_MAX_L : M17_COST_MAX)) {   /* noise: neither voice nor an end flag */
            m->n_bad++; m->bad_run++;
            return;                                  /* the grid stays where good frames put it */
        }
        bits_to_bytes(db, 144, pl);
        m->fn = (uint16_t)(pl[0] << 8 | pl[1]);
        good_frame(m);
        if (m->voice_cb && m->in_call && !m->mute) {   /* voice only inside an identified call */
            m->voice_cb(m->ctx, pl + 2); m->voice_cb(m->ctx, pl + 10);
            m->n_vframes += 2;
        }
        if ((m->fn & 0x8000u) && m->in_call && m->metric <= M17_METRIC_END) str_end(m);
    }
}

int m17_rx_service(m17_rx_t *m)
{
    uint32_t t0;
    int st = m->stage;
    if (st == 0 && !m->ready) return 0;
    t0 = m->tsc ? m->tsc() : 0;
    if (st == 0) service_frame(m);                                   /* -> stage 1, or 0 if dropped */
    else if (st == 1) { service_vit_start(m); m->stage = 2; }
    else if (st == 2) { if (k5_run(&m->vit, m->cs, M17_VIT_CHUNK)) m->stage = 3; }
    else { service_viterbi(m); m->stage = 0; }
    if (m->tsc) {
        uint32_t dt = m->tsc() - t0;
        if (dt > m->dec_cyc_max) m->dec_cyc_max = dt;
        if (dt > m->stage_cyc_max[st]) m->stage_cyc_max[st] = dt;
    }
    return 1;
}

M17_COLD void m17_rx_restart(m17_rx_t *m)
{
    m->active = 0; m->ready = 0; m->stage = 0; m->fly_ok = 0; m->fly_run = 0;
    m->an = 0; m->bad_run = 0;
    m->in_call = 0; m->lich_mask = 0;               /* no time passed in fe->t: what comes now may be another call */
    m->pkt = 0;
}

M17_COLD int m17_rx_init(m17_rx_t *m, dmr_rx_t *fe, m17_voice_cb vcb, m17_call_cb ccb, void *ctx)
{
    unsigned i;
    unsigned char *z = (unsigned char *)m;
    for (i = 0; i < sizeof(*m); i++) z[i] = 0;
    m->fe = fe; m->voice_cb = vcb; m->call_cb = ccb; m->ctx = ctx;
    for (i = 0; i < M17_SYNC_SYMS; i++) lsf_sym[i] = (signed char)m17_sym((M17_SYNC_LSF >> (14 - 2 * i)) & 3);
    for (i = 0; i < M17_SYNC_SYMS; i++) pkt_sym[i] = (signed char)m17_sym((M17_SYNC_PKT >> (14 - 2 * i)) & 3);
    return dmr_rx_add_sync(fe, lsf_sym, M17_SYNC_SYMS, SYNC_THR, on_sync, m);
}
