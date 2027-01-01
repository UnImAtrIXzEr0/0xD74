/* M17 texts on the ARM side: which message addressees are M17 texts, and a received text (UTF-8) as the display's ASCII.
   Shared with the host test (src/test/pager_addr_test.c). */
#ifndef M17_TEXT_H
#define M17_TEXT_H
#include <stdint.h>

/* An addressee "M17" is a text to the destination of the PTT band's M17 channel (its UR field: a reflector's module, ECHO,
   ALL), "M17" + a callsign of up to 6 characters one to that station: the 9-character field holds no more. 0 = neither,
   1 = the channel's destination, 2 = the callsign a[3..]. The rest of the field NUL or space */
static inline int m17_addr(const uint8_t *a)
{
    int i = 3;
    if (a[0] != 'M' || a[1] != '1' || a[2] != '7') return 0;
    while (i < 9 && ((a[i] >= 'A' && a[i] <= 'Z') || (a[i] >= '0' && a[i] <= '9') || a[i] == '/' || a[i] == '-' || a[i] == '.')) i++;
    if (i < 9 && a[i] && a[i] != ' ') return 0;
    for (; i < 9; i++) if (a[i] && a[i] != ' ') return 0;
    return a[3] && a[3] != ' ' ? 2 : 1;
}

/* n bytes of UTF-8 (to the first NUL) -> printable ASCII, at most max characters; returns their number. German umlauts
   as two letters, a line end as a space, any other character outside ASCII as one '?' */
static inline int m17_ascii(const char *in, int n, char *out, int max)
{
    int i = 0, k = 0;
    while (i < n && in[i] && k < max) {
        unsigned c = (uint8_t)in[i++];
        if (c < 0x20) out[k++] = ' ';
        else if (c < 0x7F) out[k++] = (char)c;
        else if (c == 0xC3 && i < n && ((uint8_t)in[i] & 0xC0) == 0x80) {
            unsigned d = (uint8_t)in[i++];
            const char *r = d == 0xA4 ? "ae" : d == 0xB6 ? "oe" : d == 0xBC ? "ue" : d == 0x84 ? "Ae" : d == 0x96 ? "Oe"
                          : d == 0x9C ? "Ue" : d == 0x9F ? "ss" : "?";
            out[k++] = r[0];
            if (r[1] && k < max) out[k++] = r[1];
        } else {
            while (i < n && ((uint8_t)in[i] & 0xC0) == 0x80) i++;      /* the rest of this character */
            out[k++] = '?';
        }
    }
    return k;
}

/* A text from the DSP (cmd 0x5E with bit 7 of the flags; hook.c mt_chunk_make) in 16-byte chunks:
   [0] chunk index | 0x80 last; [1] 0x80 | band | kind << 1 (0 a packet's text, 1 the text of the call shown, 2 its caller's position: m17_pos.h) | cut << 3;
   chunk 0: [2] text length, [3..8] the sender, [9..14] the destination (base-40, as on air), [15] text 0;
   chunk k: [2..15] text 1 + 14 (k - 1)..
   m17_asm takes one chunk; 1 = the text is complete in a. A lost chunk: no text. */
#define M17_ASM_MAX 248
typedef struct { char raw[M17_ASM_MAX]; uint8_t src[6], dst[6], flags; int len, next; } m17_asm_t;
static inline int m17_asm(m17_asm_t *a, const volatile uint8_t *d)
{
    int idx = d[0] & 0x7F, last = (d[0] & 0x80) != 0, i, from;
    if (idx == 0) {
        a->flags = d[1]; a->len = d[2] > M17_ASM_MAX ? M17_ASM_MAX : d[2];
        for (i = 0; i < 6; i++) { a->src[i] = d[3 + i]; a->dst[i] = d[9 + i]; }
        a->raw[0] = (char)d[15];
        a->next = 1;
    } else {
        if (a->next <= 0 || idx != a->next) { a->next = -1; return 0; }
        from = 1 + 14 * (idx - 1);
        for (i = 0; i < 14 && from + i < a->len; i++) a->raw[from + i] = (char)d[2 + i];
        a->next = idx + 1;
    }
    if (!last) return 0;
    a->next = -1;
    return a->len > 0;
}
#endif
