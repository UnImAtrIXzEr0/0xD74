/*
 * M17 (https://spec.m17project.org) frame-layer coding shared by m17_rx.c / m17_tx.c:
 * CRC-16 (poly 0x5935), Golay(24,12) for the LICH, base-40 callsigns, the type-3 -> type-4
 * interleaver (45x + 92x^2 mod 368), randomizer and puncture patterns P1 (LSF) / P2 (stream).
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
static inline unsigned m17_type_can(unsigned t) { return m17_type_v3(t) ? t & 15u : t >> 7 & 15u; }

typedef struct {                  /* link setup data, as on air (big-endian fields) */
    uint8_t dst[6], src[6], type[2], meta[14], crc[2];
} m17_lsf_t;

uint16_t m17_crc(const uint8_t *p, int n);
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

/* 4FSK: dibit (b1 b0) -> symbol: 00 +1, 01 +3, 10 -1, 11 -3 */
static inline int m17_sym(int dibit) { return dibit == 1 ? 3 : dibit == 0 ? 1 : dibit == 2 ? -1 : -3; }

#endif
