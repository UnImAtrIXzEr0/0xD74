/* pager_tx.c pager_addr: which APRS addressees are pages. ./pager_addr_test -> PASS */
#include <stdio.h>
#include <string.h>
#define PAGER_HOST_TEST
#include "../arm/pager_tx.c"
#include "../arm/m17_pos.h"
#include <math.h>
#include <stdlib.h>

static int fails, num;
static void tf(const char *a9, int want, uint32_t ric, uint32_t func)
{
    uint8_t a[9]; uint32_t r = 0, f = 9; int got;
    memset(a, 0, 9); memcpy(a, a9, strlen(a9) < 9 ? strlen(a9) : 9);
    got = pager_addr(a, &r, &f);
    if ((got != 0) != want || (want && got != 1 + num) || (want && (r != ric || f != func))) { fails++; printf("FAIL '%s': %d %u %u\n", a9, got, r, f); }
}
static void t(const char *a9, int want, uint32_t ric) { tf(a9, want, ric, 3); }      /* no letter: sub-RIC D */
int main(void)
{
    t("PG1", 1, 1); t("PG2097151", 1, 2097151); t("PG208    ", 1, 208); t("PG0012", 1, 12);
    t("PG0", 0, 0); t("PG2097152", 0, 0); t("PG12AB", 0, 0); t("PGX", 0, 0); t("pg123", 0, 0); t("PG", 0, 0);
    tf("PG208A", 1, 208, 0); tf("PG208B  ", 1, 208, 1); tf("PG208C", 1, 208, 2); tf("PG208D", 1, 208, 3);
    tf("PG123456B", 1, 123456, 1); tf("P1234567B", 1, 1234567, 1); tf("P2097151D", 1, 2097151, 3);
    t("PG208E", 0, 0); t("PG208BB", 0, 0); t("PG208B1", 0, 0); t("PGB", 0, 0); t("PG208 B", 0, 0);
    t("P1234567", 0, 0); t("P123456B", 0, 0); t("P2097152B", 0, 0); t("P1234567E", 0, 0); t("P0000000B", 0, 0);
    /* PG is also a Dutch callsign prefix: PG5B is a station; RIC 5 with a sub-RIC is PG05B */
    t("PG1A", 0, 0); t("PG5B", 0, 0); t("PG2D     ", 0, 0); tf("PG05B", 1, 5, 1); t("PG5", 1, 5);
    num = 1; tf("PG208N", 1, 208, 0); tf("PG05N   ", 1, 5, 0); tf("P1234567N", 1, 1234567, 0); num = 0;   /* numeric, on A */
    num = 2; tf("PG208T", 1, 208, 3); tf("P1234567T", 1, 1234567, 3); num = 0;   /* tone only: the text picks A..D */
    t("PG5T", 0, 0); t("PG208TA", 0, 0);
    { static const char *const s[] = { "A", "b", "D ", "", "E", "AB", "!" }; static const int w[] = { 0, 1, 3, -1, -1, -1, -1 }; int i;
      for (i = 0; i < 7; i++) if (pager_tone(s[i], 0x43) != w[i]) { fails++; printf("FAIL tone '%s'\n", s[i]); } }
    t("PG5N", 0, 0); t("PG208NA", 0, 0);
    t("PG12 3", 0, 0); t("XPG12", 0, 0); t("PG9999999", 0, 0);
    {   /* M17 texts: "M17" = the channel's destination, "M17" + callsign; never a page (a DMR text begins with D), and no page is one */
        static const struct { const char *a; int want; } c[] = { { "M17", 1 }, { "M17      ", 1 }, { "M17DB0WIZ", 2 }, { "M17DL1ABC", 2 },
            { "M17N0CALL", 2 }, { "M17A", 2 }, { "M17DL1/P ", 2 }, { "M17-672", 2 }, { "M17dl1abc", 0 }, { "M17 DL1AB", 0 }, { "M17DL1 AB", 0 },
            { "M17DL1AB!", 0 }, { "M1", 0 }, { "M18DL1ABC", 0 }, { "PG208", 0 }, { "DM2621234", 0 }, { "DL1ABC", 0 }, { "", 0 } };
        unsigned i;
        for (i = 0; i < sizeof c / sizeof c[0]; i++) {
            uint8_t a[9]; uint32_t r, f;
            memset(a, 0, 9); memcpy(a, c[i].a, strlen(c[i].a));
            if (m17_addr(a) != c[i].want || (c[i].want && pager_addr(a, &r, &f))) { fails++; printf("FAIL M17 addressee '%s': %d\n", c[i].a, m17_addr(a)); }
        }
    }
    {   /* a received M17 text is UTF-8, the display ASCII */
        static const struct { const char *in; int max; const char *out; } c[] = {
            { "Hello, world!", 67, "Hello, world!" }, { "Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln, \xC3\x84\xC3\x96\xC3\x9C \xC3\xA4", 67, "Gruesse aus Koeln, AeOeUe ae" },
            { "a\nb\tc\x7F", 67, "a b c?" }, { "\xE2\x82\xAC" "5 \xF0\x9F\x98\x80!", 67, "?5 ?!" }, { "caf\xC3\xA9", 67, "caf?" },
            { "x\xC3", 67, "x?" }, { "\x80\x80y", 67, "?y" }, { "abcdef", 3, "abc" }, { "ab\xC3\xBC", 3, "abu" }, { "", 67, "" } };
        unsigned i;
        for (i = 0; i < sizeof c / sizeof c[0]; i++) {
            char o[80]; int n = m17_ascii(c[i].in, (int)strlen(c[i].in), o, c[i].max);
            o[n] = 0;
            if (strcmp(o, c[i].out)) { fails++; printf("FAIL M17 text '%s': '%s'\n", c[i].out, o); }
        }
    }
    {   /* the position in an M17 call's META field: locator, distance and direction, against floating point */
        static const struct { double la, lo, la0, lo0; const char *line; } c[] = {
            { 52.52, 13.405, 52.375, 9.732, "JO62QM 249km E" }, { 52.375, 9.732, 52.375, 9.732, "JO42UI 0.0km" },
            { 52.3760, 9.7400, 52.375, 9.732, "JO42UJ 0.5km E" }, { 48.137, 11.575, 52.375, 9.732, "JN58SD 489km S" },
            { -33.868, 151.209, 52.375, 9.732, 0 }, { 40.713, -74.006, 52.375, 9.732, 0 }, { 64.01, 179.9, 64.01, -179.9, "RP94WA 9.7km W" }, { 52.385, 9.722, 52.375, 9.732, "JO42UJ 1.3km NW" } };
        unsigned i; int k;
        for (i = 0; i < sizeof c / sizeof c[0]; i++) {
            char o[24], h[13];
            int32_t la, lo, la0 = (int32_t)(c[i].la0 * 600000), lo0 = (int32_t)(c[i].lo0 * 600000);
            uint32_t a = (uint32_t)(int32_t)(c[i].la / 90 * 8388607) & 0xFFFFFFu, b = (uint32_t)(int32_t)(c[i].lo / 180 * 8388607) & 0xFFFFFFu;
            sprintf(h, "%06X%06X", (unsigned)a, (unsigned)b);
            if (!mp_parse(h, 12, &la, &lo) || fabs(la / 600000.0 - c[i].la) > 3e-5 || fabs(lo / 600000.0 - c[i].lo) > 5e-5) { fails++; printf("FAIL M17 position %s: %d %d\n", h, (int)la, (int)lo); continue; }
            k = mp_line(la, lo, 1, la0, lo0, o);
            if (k > 20 || (c[i].line && strcmp(o, c[i].line))) { fails++; printf("FAIL M17 position line '%s': '%s'\n", c[i].line ? c[i].line : "(length)", o); }
            if (!c[i].line) printf("far: %s\n", o);
        }
        if (mp_parse("12345", 5, 0, 0) || mp_parse("00000G000000", 12, 0, 0)) { fails++; printf("FAIL M17 position: junk taken\n"); }
        {   /* 20000 pairs within some hundred km: the distance within 1 % + 100 m of the great circle's */
            uint32_t r = 12345u; int n, worst = 0; double wr = 0, wd = 0;
            for (n = 0; n < 20000; n++) {
                double v[4], d, e, rad = 3.14159265358979 / 180, x; int dir; uint32_t u;
                for (k = 0; k < 4; k++) { r = r * 1664525u + 1013904223u; v[k] = (r >> 8) / 16777216.0; }
                v[0] = v[0] * 140 - 70; v[1] = v[1] * 360 - 180;
                if (n & 1) { v[2] = v[2] * 170 - 85; v[3] = v[3] * 360 - 180; }       /* anywhere */
                else { v[2] = v[0] + (v[2] - 0.5) * 6; v[3] = v[1] + (v[3] - 0.5) * 8; }
                if (v[3] > 180) v[3] -= 360;
                if (v[3] < -180) v[3] += 360;
                x = sin((v[2] - v[0]) * rad / 2) * sin((v[2] - v[0]) * rad / 2) + cos(v[0] * rad) * cos(v[2] * rad) * sin((v[3] - v[1]) * rad / 2) * sin((v[3] - v[1]) * rad / 2);
                d = 2 * 6371.0088 * asin(sqrt(x));
                u = mp_dist((int32_t)(v[0] * 600000), (int32_t)(v[1] * 600000), (int32_t)(v[2] * 600000), (int32_t)(v[3] * 600000), &dir);
                if (u > MP_FAR) u = mp_dist_far((int32_t)(v[0] * 600000), (int32_t)(v[1] * 600000), (int32_t)(v[2] * 600000), (int32_t)(v[3] * 600000));
                e = fabs(u / 10.0 - d);
                if (e / (0.1 + d * 0.01) > wr) { wr = e / (0.1 + d * 0.01); wd = d; }
                if (e > 0.1 + d * 0.01) { if (!worst++) printf("FAIL M17 distance %.4f %.4f -> %.4f %.4f: %.1f, %.1f km\n", v[0], v[1], v[2], v[3], u / 10.0, d); }
            }
            if (worst) { fails++; printf("FAIL M17 distance: %d of 20000 off\n", worst); }
            if (getenv("MP_V")) printf("worst %.2f of the limit at %.0f km\n", wr, wd);
        }
    }
    {   /* digits only: a numeric page */
        static const struct { const char *s; int num; } c[] = { { "12345", 1 }, { "0681 123-45", 1 }, { "(0681) 1", 1 },
            { "", 0 }, { " - ", 0 }, { "12a", 0 }, { "+49", 0 }, { "U1", 0 }, { "1*2", 0 }, { "DL1ABC: 12", 0 } };
        unsigned i;
        for (i = 0; i < sizeof c / sizeof c[0]; i++)
            if (pocsag_numeric(c[i].s, 0x43) != c[i].num) { fails++; printf("FAIL numeric '%s'\n", c[i].s); }
    }
    {   /* DMR: is our timeslot taken? m: DSP_CH of the PTT band: 1 voice on an unknown slot, 2 TS1, 4 TS2, 8 downlink */
        /* on: the timeslot of the call on the display, 0 = not known, another mode or the other band */
        static const struct { uint32_t m; int slot, live, on, busy; } c[] = {
            { 8, 2, 0, 0, 0 }, { 8 | 4, 2, 0, 0, 1 }, { 8 | 2, 1, 0, 0, 1 }, { 8 | 1, 2, 0, 0, 1 },     /* free; ours; unknown */
            { 8 | 2, 2, 1, 1, 0 }, { 8 | 4, 1, 1, 2, 0 }, { 8, 2, 1, 1, 0 },                            /* the call we hear is on the other slot */
            { 8 | 2 | 4, 2, 1, 1, 1 }, { 8 | 2 | 1, 2, 1, 1, 1 },                                       /* both slots; maybe ours */
            { 8, 2, 1, 0, 1 }, { 0, 2, 1, 0, 1 }, { 8 | 2, 2, 1, 0, 1 },                                /* a call without a known slot, or on the other band */
            { 8 | 2, 2, 1, 2, 1 }, { 8 | 4, 1, 1, 1, 1 }, { 8, 2, 1, 2, 1 } };                          /* on ours, no voice burst read yet or a fade, the other slot talks */
        unsigned i;
        for (i = 0; i < sizeof c / sizeof c[0]; i++)
            if (slot_busy(c[i].m, c[i].slot, c[i].live, c[i].on) != c[i].busy) { fails++; printf("FAIL slot_busy %u\n", i); }
    }
    {   /* Send or Re-TX pressed again while the text waits */
        static const char a[0x44] = "Test 1", b[0x44] = "Test 1", c[0x44] = "Test 12", e[0x44] = "Test";
        char f[0x43], g[0x43]; int i;
        for (i = 0; i < 0x43; i++) f[i] = g[i] = 'x';
        if (!same_text(5, b, 5, a) || same_text(6, b, 5, a) || same_text(5, c, 5, a) || same_text(5, e, 5, a) || !same_text(5, f, 5, g)) { fails++; printf("FAIL same_text\n"); }
        g[0x42] = 'y'; if (same_text(5, f, 5, g)) { fails++; printf("FAIL same_text, last character\n"); }
    }
    printf(fails ? "FAILED (%d)\n" : "PASS\n", fails);
    return fails != 0;
}
