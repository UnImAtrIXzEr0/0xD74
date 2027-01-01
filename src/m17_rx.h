/*
 * M17 receiver (voice, the text in a call's META field, packets) for the TH-D74 DSP project.
 *
 * Runs on the DMR receiver's 4800 sym/s front end (dmr_rx.h; its RRC is alpha 0.2, M17 uses 0.5 -> a
 * little ISI, fine for strong signals). The LSF sync word is registered as an extra correlator pattern;
 * the stream sync is its exact negative, so the correlator (sign-blind) finds both and the frame type is
 * resolved from the band's polarity once known, else from the 40 ms +3/-3 preamble that precedes an LSF
 * (stream frames are then validated by their Golay-coded LICH). Each 40 ms frame is collected as it
 * arrives and decoded in two stages: soft bits / derandomize / deinterleave (+ LICH), then Viterbi.
 * Inside a call the frames follow each other every 40 ms whether their sync word was heard or not; a stream frame
 * has no check of its own, so what the Viterbi decoder had to correct says whether it is one (m17_rx.c M17_METRIC_MAX).
 * A packet (Packet Mode: a Link Setup Frame, then 1 to 33 frames of 25 bytes with their own sync word) is followed on the
 * 40 ms grid its LSF sets, without a correlator of its own: the specification allows no packet without that LSF, and
 * without it nobody would know whom it is from. Each frame's sync word is looked for where it is due and gives timing
 * and levels. BERT frames are not received.
 * Output: Codec2 3200 frames (8 bytes / 20 ms), caller information (base-40 callsigns), a call's text, packets.
 * Freestanding C99 (host + C674x).
 */
#ifndef M17_RX_H
#define M17_RX_H
#include <stdint.h>
#include "dmr_rx.h"
#include "k5.h"
#include "m17.h"

/* a call goes on over 6 lost frames (240 ms, spec 2.2.0): that long after the last frame received, the 7th frame has been
   collected; and half a frame for the decoder's delay. Received: decoded, or its stream sync word seen where the call's
   frames are due ("A frame counts as received when its Stream Sync Burst is detected, even if its contents cannot be
   decoded") */
#define M17_LOST_SAMPLES (15u * M17_SYMS * DMR_SPS / 2u)

typedef void (*m17_voice_cb)(void *ctx, const uint8_t c2[8]);
/* kind 0 = LSF (start), 1 = LSF rebuilt from the LICH (late entry), 2 = end of stream, 3 = the same call, its caller known
   only now, 4 = the call's text (META Text Data) is complete: m->text; src/dst NUL-terminated. src is the caller: behind a repeater or gateway the station it relays (Extended
   Callsign Data in META), if it says so, else the LSF's source */
typedef void (*m17_call_cb)(void *ctx, int kind, const char *src, const char *dst, uint16_t type);

/* a packet received whole and its CRC right: its first `kept` bytes (the data type specifier first), of `len` without
   the CRC */
typedef void (*m17_pkt_cb)(void *ctx, const uint8_t *data, int kept, int len);
#define M17_TEXT_MAX 52                   /* META Text Data: 4 blocks of 13 bytes */

typedef struct {
    dmr_rx_t *fe;
    /* frame being collected */
    int      active;
    uint32_t ts;                 /* sample time of the last sync symbol */
    float    g, c, start_c2;
    int      nsym;
    float    sv[M17_PLD_SYMS];
    int      ready, on_grid;
    uint32_t ready_ts;
    float    pre;                /* preamble match of the 8 symbols before the sync (1 = perfect) */
    /* decode */
    int      stage, kind;        /* kind: 0 LSF, 1 stream, 2 packet */
    float    fg, fc, fpre;       /* the decoded frame's gain / offset / preamble score and grid flag, snapshotted at */
    int      fgrid;              /* completion: decode spans several blocks and the next sync overwrites g/c/pre */
    uint8_t  t3[M17_PLD_BITS];   /* deinterleaved soft bits 0..K5_Q */
    uint8_t  cs[2 * 244];        /* depunctured code bits for the Viterbi */
    k5_dec_t vit;                /* Viterbi run in pieces (stage 2), M17_VIT_CHUNK steps per DSP block */
    int      lich_cnt;
    int      floor, metric;      /* the last stream frame's: what its bits cost at least; how far the decoder went beyond */
    /* levels over the last frames (as an LSF sync has them), in place of what 8 symbols of one sync say */
    float    ag, ac, ug, uc;     /* average; the values the frame being decoded uses */
    int      an, bad_run;        /* frames in the average; frames in a row that could not be decoded */
    /* state */
    int      pol;                /* band polarity: +1 / -1, 0 unknown */
    uint32_t expect;
    int      fly_ok, fly_run, in_call;
    int      mute;               /* the call is data or encrypted (m17_type_mute), or 3: of another Channel Access Number
                                    than can_flt asks for: shown, but no voice frames go out */
    int      can_flt;            /* the caller's: Channel Access Number + 1 to play, 0 = any (the specification: "A receiver
                                    may optionally allow reception from sources only if their transmitted CAN value
                                    matches the receiver's own") */
    m17_lsf_t lsf;
    uint8_t  lich_buf[30];
    int      lich_mask;
    uint8_t  caller[6];          /* src as on air */
    int      ecd;                /* it is from Extended Callsign Data */
    char     src[12], dst[12];
    uint16_t fn;
    uint32_t last_ok_t;          /* (fe->t) the last frame decoded; a frame received, see M17_LOST_SAMPLES */
    uint32_t last_rx_t;
    int      real;               /* the frame being collected began with a sync word, not on the grid alone */
    float    tfr, trate;         /* the call's frame clock (m17_rx.c TRK_A): the part of a sample behind expect, samples per frame off ours */
    uint8_t  tn;                 /* sync words in it */
    /* the call's text: blocks as they come in the LSF and with the superframes */
    char     text[M17_TEXT_MAX + 1];
    uint8_t  text_want, text_have, text_done;
    /* the caller's position (META GNSS Position Data, bytes 3 to 8: latitude, longitude), told with call_cb kind 5: the
       first of a call, and a changed one M17_POS_EVERY later (a moving station sends a new one each superframe; the
       display needs one now and then) */
    uint8_t  pos[6], pos_told;
    uint32_t pos_t;              /* (fe->t) when it was told */
    /* packet mode */
    int      pkt;                /* the LSF began a packet: its frames are due on the grid */
    int      pkt_n, pkt_len;     /* frames and bytes so far */
    int      apk, fpk;           /* the frame being collected was begun as a packet's; the one being decoded */
    uint16_t pkt_crc;
    uint8_t *pkt_buf;            /* the caller's, pkt_max bytes: none = packets are not followed. A longer packet is
                                    checked whole, its beginning kept */
    int      pkt_max;
    m17_pkt_cb pkt_cb;
    /* stats */
    uint32_t n_sync, n_fly, n_lsf_ok, n_lsf_bad, n_str, n_lich_ok, n_lich_bad, n_vframes, n_late, n_end, n_drop, n_bad;
    uint32_t n_pkt_ok, n_pkt_bad;
    uint32_t dec_cyc_max, stage_cyc_max[4];
    uint32_t (*tsc)(void);
    m17_voice_cb voice_cb;
    m17_call_cb  call_cb;
    void    *ctx;
} m17_rx_t;

int  m17_rx_init(m17_rx_t *m, dmr_rx_t *fe, m17_voice_cb vcb, m17_call_cb ccb, void *ctx);
void m17_rx_block(m17_rx_t *m);          /* after each dmr_rx_process(fe, ...) */
int  m17_rx_service(m17_rx_t *m);        /* one decode stage; 1 if it did work */
void m17_rx_restart(m17_rx_t *m);

#endif
