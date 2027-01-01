/* DMR talker alias on the ARM side: the caller's own text, sent along with the voice (ETSI TS 102 361-2, 5.4.3, 7.1.1.4,
   7.1.1.5, 7.2.18, 7.2.19; Motorola calls it "in-band caller alias"). A header and up to three blocks of 7 octets each, in
   the embedded signalling of the voice superframes; the DSP passes each block on as received (cmd 0x6B, hook.c ta_send).
   Header octet 0: format (2 bits: 0 = 7-bit characters, 1 = ISO 8-bit, 2 = UTF-8, 3 = UTF-16BE), length (5 bits), then
   the text: 7-bit characters from the next bit on (49 bits in the header), the others from the next octet (the bit
   between is reserved). Blocks 1..3 carry 56 more bits each: 31 / 27 / 13 characters at most.
   Shared with the host test (src/test/dmr_ta_test.c). */
#ifndef DMR_TA_H
#define DMR_TA_H
#include <stdint.h>

#define DMR_TA_MAX 31
typedef struct {
    uint32_t src;                 /* whose: the caller's ID */
    uint8_t  blk[4][7], have;     /* the blocks, bit per block received */
    char     txt[DMR_TA_MAX + 1]; /* the text as the display's ASCII, "" = none (yet) */
} dmr_ta_t;

/* one character (Unicode) as the display's ASCII: German umlauts as two letters, a control character as a space, any
   other outside ASCII as '?' */
static inline int dmr_ta_chr(char *out, int k, unsigned cp)
{
    const char *r = 0;
    if (k >= DMR_TA_MAX) return k;
    if (cp < 0x20) out[k++] = ' ';
    else if (cp < 0x7F) out[k++] = (char)cp;
    else {
        r = cp == 0xE4 ? "ae" : cp == 0xF6 ? "oe" : cp == 0xFC ? "ue" : cp == 0xC4 ? "Ae" : cp == 0xD6 ? "Oe"
          : cp == 0xDC ? "Ue" : cp == 0xDF ? "ss" : "?";
        out[k++] = r[0];
        if (r[1] && k < DMR_TA_MAX) out[k++] = r[1];
    }
    return k;
}

/* the text of the blocks there are, into t; 1 = it is whole (header and every block its length asks for), 0 = not yet.
   The length counts characters (table 7.26); in UTF-8 some senders count octets: a text ends at its length in characters,
   at a NUL, or where the blocks received in a row end, whichever comes first */
static inline int dmr_ta_text(const dmr_ta_t *a, char t[DMR_TA_MAX + 1])
{
    uint8_t b[28];
    int fmt, len, bpc, start, avail, need, nb, i, k = 0, n;
    t[0] = 0;
    if (!(a->have & 1)) return 0;
    fmt = a->blk[0][0] >> 6; len = a->blk[0][0] >> 1 & 31;
    bpc = fmt == 0 ? 7 : fmt == 3 ? 16 : 8;
    start = fmt == 0 ? 7 : 8;
    if (len * bpc > 224 - start) len = (224 - start) / bpc;      /* more than four blocks hold: what they hold */
    need = start + len * bpc;
    nb = need <= 56 ? 0 : (need - 56 + 55) / 56;                 /* blocks behind the header */
    for (i = 1; i <= nb; i++) if (!(a->have >> i & 1)) return 0;
    for (n = 1; n < 4 && (a->have >> n & 1); n++) ;              /* blocks in a row, header included */
    avail = 56 * (fmt == 2 ? n : nb + 1);
    for (i = 0; i < 28; i++) b[i] = a->blk[i / 7][i % 7];
    if (fmt == 0) {
        for (i = 0; i < len; i++) {
            int p = start + 7 * i, j;
            unsigned c = 0;
            for (j = 0; j < 7; j++) c = c << 1 | (b[(p + j) >> 3] >> (7 - ((p + j) & 7)) & 1u);
            if (!c) break;
            k = dmr_ta_chr(t, k, c);
        }
    } else if (fmt == 3) {
        for (i = 0; i < len; i++) {
            unsigned c = (unsigned)b[1 + 2 * i] << 8 | b[2 + 2 * i];
            if (!c) break;
            if (c >= 0xDC00 && c < 0xE000) continue;             /* the second half of a character outside the BMP */
            k = dmr_ta_chr(t, k, c >= 0xD800 && c < 0xDC00 ? 0xFFFD : c);
        }
    } else {
        int end = avail / 8, chars = 0;
        for (i = 1; i < end && chars < len; chars++) {
            unsigned c = b[i++];
            if (!c) break;
            if (fmt == 2 && c >= 0xC0) {                         /* UTF-8: a lead octet and its followers */
                int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
                c &= 0x3Fu >> more;
                while (more-- && i < end && (b[i] & 0xC0) == 0x80) c = c << 6 | (b[i++] & 0x3Fu);
                if (more >= 0) c = 0xFFFD;                       /* cut short */
            } else if (fmt == 2 && c >= 0x80) c = 0xFFFD;        /* a follower on its own */
            k = dmr_ta_chr(t, k, c);
        }
    }
    while (k > 0 && t[k - 1] == ' ') k--;
    t[k] = 0;
    return 1;
}

/* a block for the call of src; 1 = the text changed (a->txt). Another caller: the alias starts anew. A block that
   differs from the one we have: a new text begins (the same caller changed it, or another caller took the slot and
   his LC has not come yet): the old text stands until the new one is whole, its blocks are not mixed with the new */
static inline int dmr_ta_put(dmr_ta_t *a, uint32_t src, int blk, const volatile uint8_t *d)
{
    char t[DMR_TA_MAX + 1];
    int i, same = 1;
    blk &= 3;
    if (src != a->src) { a->src = src; a->have = 0; a->txt[0] = 0; }
    for (i = 0; i < 7; i++) if (a->blk[blk][i] != d[i]) same = 0;
    if ((a->have >> blk & 1) && same) return 0;
    if (a->have >> blk & 1) a->have = 0;
    for (i = 0; i < 7; i++) a->blk[blk][i] = d[i];
    a->have |= (uint8_t)(1 << blk);
    if (!dmr_ta_text(a, t) || !t[0]) return 0;
    for (i = 0; t[i] && t[i] == a->txt[i]; i++) ;
    if (t[i] == a->txt[i]) return 0;
    for (i = 0; i <= DMR_TA_MAX; i++) { a->txt[i] = t[i]; if (!t[i]) break; }
    return 1;
}

/* The alias as the two things the display has room for: a callsign and a name. Most aliases read "DL1ABC Alex" (what
   BrandMeister and MMDVMHost make, and what most people enter). A first word of 3 to 8 letters and digits with at least
   one of each, at most one '/' or '-' part aside, is taken for the callsign (into call, upper case) and the rest is the
   name; any other text is all name (call = ""). Returns where the name starts in txt */
static inline const char *dmr_ta_split(const char *txt, char call[9])
{
    int n = 0, let = 0, dig = 0, i;
    call[0] = 0;
    while (txt[n] && txt[n] != ' ' && txt[n] != ',' && txt[n] != ';') n++;
    if (n < 3 || n > 8) return txt;
    for (i = 0; i < n; i++) {
        char c = txt[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c >= 'A' && c <= 'Z') let++;
        else if (c >= '0' && c <= '9') dig++;
        else if (c != '/' && c != '-') return txt;
    }
    if (!let || !dig || let + dig < 3) return txt;
    for (i = 0; i < n; i++) call[i] = txt[i] >= 'a' && txt[i] <= 'z' ? (char)(txt[i] - 32) : txt[i];
    call[n] = 0;
    while (txt[n] == ' ' || txt[n] == ',' || txt[n] == ';') n++;
    return txt + n;
}

/* What the display shows of a call, from the database entry for its ID (dbc / dbn, 0 or "" = none) and the alias:
   the callsign is the database's, else the alias's (call = 0: neither, the ID stands there); the name is the alias's
   text behind that callsign, or all of it when it names another callsign or none; else the database's name.
   buf takes the callsign when it is the alias's */
static inline void dmr_ta_names(const char *ta, const char *dbc, const char *dbn, char buf[9], const char **call, const char **name)
{
    const char *rest;
    int i;
    *call = dbc && dbc[0] ? dbc : 0; *name = dbn && dbn[0] ? dbn : 0;
    buf[0] = 0;
    if (!ta || !ta[0]) return;
    rest = dmr_ta_split(ta, buf);
    if (!*call) { if (buf[0]) *call = buf; if (rest[0]) *name = rest; return; }
    for (i = 0; buf[i] && buf[i] == (*call)[i]; i++) ;
    if (buf[0] && buf[i] == (*call)[i]) { if (rest[0]) *name = rest; }
    else *name = ta;
}
#endif
