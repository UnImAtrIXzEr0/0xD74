/* The position of the station heard, from an M17 call's META field (GNSS Position Data, M17 specification 2.2.0), for the
 * call's line on a handheld: its Maidenhead locator and, with a position of our own, how far and which way.
 * Integers only. Host test: src/test/pager_addr_test.c. */
#ifndef M17_POS_H
#define M17_POS_H
#include <stdint.h>

#define MP_LAT_MAX 54000000                     /* 90 degrees in 1/10000 minutes (pos.h POS_LAT_MAX) */
#define MP_LON_MAX 108000000
#define MP_FAR 10000u                           /* from 1000 km on the flat map: the great circle (mp_line) */

/* a 24-bit two's complement fraction of 90 (latitude) or 180 degrees (lon = 1) -> 1/10000 minutes.
   54000000 / 2^23 = 421875 / 65536; the specification's 2^23 - 1 for the pole is 1e-7 off that: 6 m at the pole */
static inline int32_t mp_angle(uint32_t v24, int lon)
{
    int neg = (v24 & 0x800000u) != 0;
    uint32_t v = neg ? (0x1000000u - v24) & 0xFFFFFFu : v24 & 0xFFFFFFu, r;
    if (v > 0x7FFFFFu) v = 0x7FFFFFu;           /* -2^23: "never used" */
    r = ((v >> 12) * 421875u >> 4) + ((v & 0xFFFu) * 421875u >> 16);
    if (r > (uint32_t)MP_LAT_MAX) r = MP_LAT_MAX;
    if (lon) r <<= 1;
    return neg ? -(int32_t)r : (int32_t)r;
}

/* the 12 hex digits the DSP sends for META bytes 3 to 8 -> latitude, longitude; 0 = not that */
static inline int mp_parse(const char *h, int n, int32_t *lat, int32_t *lon)
{
    uint32_t v[2] = { 0, 0 };
    int i;
    if (n != 12) return 0;
    for (i = 0; i < 12; i++) {
        char c = h[i];
        uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0') : c >= 'A' && c <= 'F' ? (uint32_t)(c - 'A' + 10) : 16u;
        if (d > 15u) return 0;
        v[i / 6] = v[i / 6] << 4 | d;
    }
    *lat = mp_angle(v[0], 0); *lon = mp_angle(v[1], 1);
    return 1;
}

/* the 6-character locator */
static inline void mp_locator(int32_t lat, int32_t lon, char o[7])
{
    uint32_t a = (uint32_t)(lat + MP_LAT_MAX), b = (uint32_t)(lon + MP_LON_MAX);
    if (a >= 2u * MP_LAT_MAX) a = 2u * MP_LAT_MAX - 1u;
    if (b >= 2u * MP_LON_MAX) b = 2u * MP_LON_MAX - 1u;
    o[0] = (char)('A' + b / 12000000u); b %= 12000000u;      /* 20 degrees */
    o[1] = (char)('A' + a / 6000000u);  a %= 6000000u;       /* 10 degrees */
    o[2] = (char)('0' + b / 1200000u);  b %= 1200000u;
    o[3] = (char)('0' + a / 600000u);   a %= 600000u;
    o[4] = (char)('A' + b / 50000u);                         /* 5 minutes */
    o[5] = (char)('A' + a / 25000u);                         /* 2.5 minutes */
    o[6] = 0;
}

/* cos of a latitude given in 1/10000 minutes, as a fraction of 1024: a table every 5 degrees, straight lines between
   (0.1 % off at most) */
static inline uint32_t mp_cos(int32_t lat)
{
    static const uint16_t c[19] = { 1024, 1020, 1008, 989, 962, 928, 887, 839, 784, 724, 658, 587, 512, 433, 350, 265, 178, 89, 0 };
    uint32_t a = (uint32_t)(lat < 0 ? -lat : lat), k, f;
    if (a >= (uint32_t)MP_LAT_MAX) return 0;
    k = a / 3000000u; f = a % 3000000u / 3000u;              /* f: 0..999 of the step */
    return c[k] - (uint32_t)(c[k] - c[k + 1]) * f / 1000u;
}

static inline uint32_t mp_isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; }
    return r;
}

/* from us (lat0, lon0) to the station: the distance in units of 100 m, and the direction as one of eight (0 = N, 1 = NE,
   .. 7 = NW). A flat map at the mean latitude: right to about 1 % within some hundred km, coarser beyond; what a reflector
   brings from the other side of the world reads as far away, no more. */
static inline uint32_t mp_dist(int32_t lat0, int32_t lon0, int32_t lat, int32_t lon, int *dir)
{
    int32_t dy = (lat - lat0) / 100, dl = lon - lon0, dx;    /* 1/100 minute = 18.52 m */
    uint32_t ax, ay, d, s = 0;
    if (dl > MP_LON_MAX) dl -= 2 * MP_LON_MAX; else if (dl < -MP_LON_MAX) dl += 2 * MP_LON_MAX;
    dl /= 100;
    ax = (uint32_t)(dl < 0 ? -dl : dl) * mp_cos(lat0 / 2 + lat / 2) >> 10;
    dx = dl < 0 ? -(int32_t)ax : (int32_t)ax;
    ay = (uint32_t)(dy < 0 ? -dy : dy);
    {   /* eight directions: the borders at 22.5 degrees off the axes, tan = 0.4142 = 29/70 */
        int ns = ay * 29u >= ax * 70u ? 0 : ax * 29u >= ay * 70u ? 2 : 1;      /* 0: along north-south, 2: east-west */
        *dir = ns == 0 ? (dy >= 0 ? 0 : 4) : ns == 2 ? (dx >= 0 ? 2 : 6) : dy >= 0 ? (dx >= 0 ? 1 : 7) : dx >= 0 ? 3 : 5;
    }
    while ((ax >> s) > 46000u || (ay >> s) > 46000u) s++;    /* the squares must fit 32 bits together */
    d = mp_isqrt((ax >> s) * (ax >> s) + (ay >> s) * (ay >> s)) << s;
    return (d * 463u + 1250u) / 2500u;                       /* x 18.52 m / 100 m */
}

/* cos of an angle of 0 to 180 degrees given in 1/10000 minutes, as a fraction of 32768: a table every degree, straight
   lines between (4e-5 off at most) */
static inline int32_t mp_cos15(uint32_t a)
{
    static const uint16_t c[92] = { 32768, 32763, 32748, 32723, 32688, 32643, 32588, 32524, 32449, 32365, 32270, 32166, 32052, 31928, 31795, 31651, 31499, 31336, 31164, 30983, 30792, 30592, 30382, 30163, 29935, 29698, 29452, 29197, 28932, 28660, 28378, 28088, 27789, 27482, 27166, 26842, 26510, 26170, 25822, 25466, 25102, 24730, 24351, 23965, 23571, 23170, 22763, 22348, 21926, 21498, 21063, 20622, 20174, 19720, 19261, 18795, 18324, 17847, 17364, 16877, 16384, 15886, 15384, 14876, 14365, 13848, 13328, 12803, 12275, 11743, 11207, 10668, 10126, 9580, 9032, 8481, 7927, 7371, 6813, 6252, 5690, 5126, 4560, 3993, 3425, 2856, 2286, 1715, 1144, 572, 0, 0 };
    uint32_t b, k, f;
    int32_t v;
    if (a > (uint32_t)MP_LON_MAX) a = MP_LON_MAX;
    b = a > (uint32_t)MP_LAT_MAX ? (uint32_t)MP_LON_MAX - a : a;
    k = b / 600000u; f = b % 600000u / 600u;                 /* f: 0..999 of the degree */
    v = (int32_t)c[k] - (int32_t)((uint32_t)(c[k] - c[k + 1]) * f / 1000u);
    return a > (uint32_t)MP_LAT_MAX ? -v : v;
}

/* the distance over the globe (the great circle), in units of 100 m, for what the flat map of mp_dist gets wrong. Only
   good from about 1000 km up, where the cosine of the angle between the two is far enough from 1 for its 15 bits */
static inline uint32_t mp_dist_far(int32_t lat0, int32_t lon0, int32_t lat, int32_t lon)
{
    int32_t dl = lon - lon0, s0, s1, v;
    uint32_t a0 = (uint32_t)(lat0 < 0 ? -lat0 : lat0), a1 = (uint32_t)(lat < 0 ? -lat : lat), lo = 0, hi = MP_LON_MAX;
    if (dl < 0) dl = -dl;
    if (dl > MP_LON_MAX) dl = 2 * MP_LON_MAX - dl;
    s0 = mp_cos15((uint32_t)MP_LAT_MAX - a0); if (lat0 < 0) s0 = -s0;       /* sin x = cos (90 - x) */
    s1 = mp_cos15((uint32_t)MP_LAT_MAX - a1); if (lat < 0) s1 = -s1;
    v = (s0 * s1 + ((mp_cos15(a0) * mp_cos15(a1) >> 15) * mp_cos15((uint32_t)dl))) >> 15;   /* cos c = sin sin + cos cos cos dl */
    while (hi - lo > 1000u) {                                /* the angle with that cosine, to 0.1 minute */
        uint32_t mid = lo + (hi - lo) / 2u;
        if (mp_cos15(mid) > v) lo = mid; else hi = mid;
    }
    return (lo / 100u * 463u + 1250u) / 2500u;               /* 1/100 minute = 18.52 m */
}

/* the line: "JO52AB", or "JO52AB 12.3km NE" with our own position (have0). At most 20 characters and the NUL */
static inline int mp_line(int32_t lat, int32_t lon, int have0, int32_t lat0, int32_t lon0, char *o)
{
    static const char dn[8][3] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    char *q = o + 6, t[8];
    int dir = 0, n = 0;
    uint32_t d, km;
    mp_locator(lat, lon, o);
    if (have0) {
        d = mp_dist(lat0, lon0, lat, lon, &dir);
        if (d > MP_FAR) d = mp_dist_far(lat0, lon0, lat, lon);
        *q++ = ' ';
        km = d < 1000u ? d / 10u : (d + 5u) / 10u;
        do { t[n++] = (char)('0' + km % 10u); km /= 10u; } while (km);
        while (n) *q++ = t[--n];
        if (d < 1000u) { *q++ = '.'; *q++ = (char)('0' + d % 10u); }
        *q++ = 'k'; *q++ = 'm';
        if (d) { const char *s = dn[dir]; *q++ = ' '; while (*s) *q++ = *s++; }
    }
    *q = 0;
    return (int)(q - o);
}
#endif
