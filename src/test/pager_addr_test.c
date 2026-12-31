/* pager_tx.c pager_addr: which APRS addressees are pages. ./pager_addr_test -> PASS */
#include <stdio.h>
#include <string.h>
#define PAGER_HOST_TEST
#include "../arm/pager_tx.c"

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
