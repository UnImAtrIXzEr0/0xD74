/* DMR packet data, see dmr_data.h. Formats: ETSI TS 102 361-1 (header 8.2.1, CRCs B.3) and -3 (IP bearer); the LRRP tokens
   as in the MIT-licensed RadioFoundry (docs/spec/aprs.md: BrandMeister takes these reports) and OK-DMR's ok-dmrlib. */
#include "dmr_data.h"

static void put24(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v & 0xFFFFu); }

/* CRC-CCITT of 10 bytes, inverted, with the data header's mask */
uint32_t dd_crc_header(const uint8_t *p)
{
    uint32_t c = 0;
    int i, b;
    for (i = 0; i < 10; i++) for (c ^= (uint32_t)p[i] << 8, b = 0; b < 8; b++) c = c & 0x8000u ? c << 1 ^ 0x1021u : c << 1;
    return (~c ^ 0xCCCCu) & 0xFFFFu;
}
/* CRC-32 over the packet, the bytes of each 16-bit word swapped (B.3.9); n is even */
uint32_t dd_crc_packet(const uint8_t *p, int n)
{
    uint32_t c = 0;
    int i, b;
    for (i = 0; i < n; i++) for (c ^= (uint32_t)p[i ^ 1] << 24, b = 0; b < 8; b++) c = c >> 31 ? c << 1 ^ 0x04C11DB7u : c << 1;
    return c;
}
/* one's complement sum of n bytes on top of s, not folded */
static uint32_t sum16(uint32_t s, const uint8_t *p, int n)
{
    int i;
    for (i = 0; i < n; i++) s += i & 1 ? p[i] : (uint32_t)p[i] << 8;
    return s;
}
static uint32_t fold(uint32_t s) { while (s >> 16) s = (s & 0xFFFFu) + (s >> 16); return ~s & 0xFFFFu; }

int dd_datagram(uint32_t dst, uint32_t src, uint32_t port, uint32_t ip_id, const uint8_t *p, int n, uint8_t *q)
{
    int len = 28 + n, i;
    uint32_t c;
    for (i = 0; i < 28; i++) q[i] = 0;
    q[0] = 0x45; put16(q + 2, (uint32_t)len); put16(q + 4, ip_id & 0xFFFFu);
    q[8] = 64; q[9] = 17;                       /* TTL, UDP */
    q[12] = 12; put24(q + 13, src);             /* a radio ID as an address: 12.x.y.z */
    q[16] = 12; put24(q + 17, dst);
    put16(q + 10, fold(sum16(0, q, 20)));
    put16(q + 20, port); put16(q + 22, port); put16(q + 24, (uint32_t)(8 + n));
    for (i = 0; i < n; i++) q[28 + i] = p[i];
    c = fold(sum16(sum16(17u + 8u + (uint32_t)n, q + 12, 8), q + 20, 8 + n));
    put16(q + 26, c ? c : 0xFFFFu);
    return len;
}
void dd_put_crc(uint8_t *q, int body)
{
    uint32_t c = dd_crc_packet(q, body);
    int i;
    for (i = 0; i < 4; i++) q[body + i] = (uint8_t)(c >> (8 * i));
}

int dd_udp(uint32_t dst, uint32_t src, uint32_t port, uint32_t ip_id, const uint8_t *p, int n, uint8_t *out, int max_bursts)
{
    int len = 28 + n, blocks = (len + 4 + DD_BLOCK - 1) / DD_BLOCK, body = blocks * DD_BLOCK - 4, i;
    uint8_t *h = out, *q = out + DD_BLOCK;
    if (n < 0 || blocks > 127 || 1 + blocks > max_bursts) return 0;
    h[0] = 0x02;                                /* private, no response wanted, unconfirmed */
    h[1] = (uint8_t)(0x40 | (body - len));      /* SAP 4 (IP), pad bytes: at most 11 */
    put24(h + 2, dst); put24(h + 5, src);
    h[8] = (uint8_t)(0x80 | blocks);            /* full message */
    h[9] = 0;
    put16(h + 10, dd_crc_header(h));
    for (i = len; i < body; i++) q[i] = 0;
    dd_datagram(dst, src, port, ip_id, p, n, q);
    dd_put_crc(q, body);
    return 1 + blocks;
}

/* v / max as a fraction of 2^31, rounded, at most 2^31 - 1 (long division, no 64 bits); max < 2^30 */
static uint32_t frac31(uint32_t v, uint32_t max)
{
    uint32_t q = 0, r = v;
    int i;
    if (v >= max) return 0x7FFFFFFFu;
    for (i = 0; i < 31; i++) { r <<= 1; q <<= 1; if (r >= max) { r -= max; q |= 1u; } }
    return r << 1 >= max && q < 0x7FFFFFFFu ? q + 1u : q;
}

int dd_lrrp(int32_t lat, int32_t lon, uint8_t *o)
{
    uint32_t a = frac31((uint32_t)(lat < 0 ? -lat : lat), 54000000u);      /* 2^31 = 90 degrees */
    uint32_t b = frac31((uint32_t)(lon < 0 ? -lon : lon), 108000000u);     /* 2^31 = 180 degrees */
    o[0] = 0x0D; o[1] = DD_LRRP_LEN - 2;        /* triggered location report, length */
    o[2] = 0x22; o[3] = 4; put32(o + 4, 1);     /* request ID */
    o[8] = 0x51;                                /* circle: latitude (sign and size), longitude (two's complement), radius */
    put32(o + 9, lat < 0 && a ? a | 0x80000000u : a);
    put32(o + 13, lon < 0 ? 0u - b : b);
    o[17] = 10; o[18] = 0;                      /* 10.0 m */
    return DD_LRRP_LEN;
}

uint32_t dd_aprs_id(uint32_t id)
{
    uint32_t cc = id >= 1000000u && id <= 9999999u ? id / 10000u : 0;
    if (cc < 200u || cc > 799u) return 0;       /* no country code */
    if (cc == 263u || cc == 264u) cc = 262u;    /* countries with more than one: the one of BrandMeister's master */
    if (cc >= 311u && cc <= 316u) cc = 310u;
    if (cc == 235u) cc = 234u;
    return cc * 1000u + 999u;
}
