/*
 * M17 (https://spec.m17project.org) frame-layer coding shared by m17_rx.c / m17_tx.c:
 * CRC-16 (poly 0x5935), Golay(24,12) for the LICH, base-40 callsigns, the type-3 -> type-4
 * interleaver (45x + 92x^2 mod 368), randomizer and puncture patterns P1 (LSF) / P2 (stream, BERT) / P3 (packet).
 * Constants and coding as M17 spec / libm17 (GPL-2.0-or-later); independent implementation.
 *
 * Bit conventions here: arrays of bits one per byte, frames MSB first.
 * Freestanding C99 (host + C674x).
 */
#ifndef M17_H
#define M17_H
#include <stdint.h>

#define M17_SYMS       192        /* symbols per 40 ms frame */
#define M17_SYNC_SYMS  8
#define M17_PLD_SYMS   184
#define M17_PLD_BITS   368

#define M17_SYNC_LSF   0x55F7u
#define M17_SYNC_STR   0xFF5Du    /* = LSF with every symbol negated */
#define M17_SYNC_EOT   0x555Du
#define M17_SYNC_PKT   0x75FFu    /* Packet Mode frames */
#define M17_SYNC_BERT  0xDF55u    /* = packet with every symbol negated; after a preamble that begins -3 */

#define M17_PKT_CHUNK  25         /* bytes of the packet in a frame (and a byte: last frame | counter << 2) */
#define M17_PKT_MAX    825        /* a packet with its CRC: 33 frames */
#define M17_PKT_SMS    0x05u      /* data type specifier: a NUL-terminated UTF-8 text */
#define M17_BERT_BITS  197

#define M17_TYPE_VOICE_3200 0x0005u   /* stream, voice (Codec2 3200), no encryption, CAN 0 (CAN: bits 7-10) */
#define M17_TYPE_GNSS       0x0020u   /* META holds a GNSS record (bits 5-6 = 1) */

/* What an LSF's TYPE says about the frames after it: 0 = voice to play, 1 = not voice (data, a packet, voice + data at
   1600 bit/s, a reserved value), 2 = encrypted. M17 specification 2.2.0, LSF TYPE: "A receiver shall not play a stream as
   voice unless its Data Type is Voice or Voice+Data and the receiver supports the stream's Encryption Type"; reserved bits
   (12-15) are ignored.
   Two layouts are on the air. Specification 2: bit 0 stream, 1-2 data type (2 = voice), 3-4 encryption, 5-6 its subtype
   (META type), 7-10 CAN, 11 signed. Specification 3 (draft of 16.11.2025): bits 12-15 payload (1 data, 2 voice, 15 packet;
   0 = the older layout), 9-11 encryption, 8 signed, 4-7 META type, 0-3 CAN. So a TYPE whose bits 12-15 hold one of the
   three values that draft defines is read its way, any other one as specification 2 says. Gateways were seen to send
   plain voice with those bits set at random (C005), so what reads as plain voice in the older layout is that. */
static inline int m17_type_v3(unsigned t) { unsigned p = t >> 12; return (p == 1u || p == 2u || p == 15u) && (t & 0x1Fu) != 5u; }
static inline int m17_type_mute(unsigned t)
{
    if (m17_type_v3(t)) return t >> 9 & 7u ? 2 : t >> 12 != 2u;
    if (!(t & 1u)) return 1;                                      /* a packet's LSF: no stream */
    if (t >> 3 & 3u) return 2;
    return (t >> 1 & 3u) != 2u;
}
/* the LSF starts a packet (Packet Mode), not a stream */
static inline int m17_type_packet(unsigned t) { return m17_type_v3(t) ? t >> 12 == 15u : !(t & 1u); }
/* META holds Extended Callsign Data (no encryption, META type 2): the station a repeater or gateway relays */
static inline int m17_type_ecd(unsigned t)
{
    return m17_type_v3(t) ? (t & 0x0EF0u) == 0x0020u : (t & 0x78u) == 0x40u;
}
/* META holds Text Data (no encryption, META type 0; the draft: 3) */
static inline int m17_type_text(unsigned t)
{
    return m17_type_v3(t) ? (t & 0x0EF0u) == 0x0030u : (t & 0x78u) == 0u;
}
/* META holds GNSS Position Data (no encryption, META type 1) */
static inline int m17_type_gnss(unsigned t)
{
    return m17_type_v3(t) ? (t & 0x0EF0u) == 0x0010u : (t & 0x78u) == 0x20u;
}
static inline unsigned m17_type_can(unsigned t) { return m17_type_v3(t) ? t & 15u : t >> 7 & 15u; }

typedef struct {                  /* link setup data, as on air (big-endian fields) */
    uint8_t dst[6], src[6], type[2], meta[14], crc[2];
} m17_lsf_t;

uint16_t m17_crc(const uint8_t *p, int n);
uint16_t m17_crc_more(uint16_t crc, const uint8_t *p, int n);    /* in pieces: begin with 0xFFFF */
/* a text as a packet: the SMS type, the text (n bytes, up to the first NUL), a NUL, the CRC; returns its length, 0 = no
   room in out[max] */
int      m17_packet_sms(const char *text, int n, uint8_t *out, int max);
void     m17_lsf_set_crc(m17_lsf_t *l);
int      m17_lsf_crc_ok(const m17_lsf_t *l);

uint32_t m17_golay24_encode(uint16_t data12);                    /* data << 12 | check */
int      m17_golay24_decode(uint32_t cw, uint16_t *data12);      /* corrected errors, -1 if > 3 */

/* LICH: 5 bytes of LSF (chunk cnt 0..5) + counter -> 96 bits; decode returns cnt or -1 */
void     m17_lich_chunk(const m17_lsf_t *l, int cnt, uint8_t out6[6]);
void     m17_lich_encode(const uint8_t in6[6], uint8_t bits96[96]);
int      m17_lich_decode(const uint8_t bits96[96], uint8_t out6[6], int *errs);

/* callsigns: base-40, 6 bytes big-endian; out >= 10 chars ("@ALL" for broadcast, "" if reserved) */
void     m17_call_decode(const uint8_t in6[6], char *out);
int      m17_call_encode(const char *in, uint8_t out6[6]);       /* 0 ok, -1 invalid */

static inline int m17_intrl(int i) { return (int)((45u * (unsigned)i + 92u * (unsigned)i * (unsigned)i) % 368u); }
int      m17_rand_bit(int i);                                     /* randomizer bit for type-4 bit i */
int      m17_p1(int i);                                           /* 1 = keep coded bit i (LSF) */
static inline int m17_p2(int i) { return i % 12 != 11; }
static inline int m17_p3(int i) { return (i & 7) != 7; }         /* packet frames: 420 -> 368 bits */

/* BERT: the PRBS9 x^9 + x^5 + 1 as the specification's generator makes it (state 1 at the start: 0000 1000 1100 ...) */
static inline int m17_prbs9(uint16_t *st)
{
    int b = (*st >> 8 ^ *st >> 4) & 1;
    *st = (uint16_t)((*st << 1 | (unsigned)b) & 0x1FFu);
    return b;
}

/* 4FSK: dibit (b1 b0) -> symbol: 00 +1, 01 +3, 10 -1, 11 -3 */
static inline int m17_sym(int dibit) { return dibit == 1 ? 3 : dibit == 0 ? 1 : dibit == 2 ? -1 : -3; }

#endif
