/* PAGES.CSV line (src/arm/ui.c page_csv): every line, whatever the page's text, has to fit a log message (sdlook.c APPEND_MAX,
 * a longer one is cut), end in CR LF and keep its quotes paired.   ./page_csv_test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define APPEND_MAX 200
#define BAND_FREQ(b) ((b) ? 439987500u : 1299999999u)
#define TIME_GET(t, r) memset(t, 26, 6)
static char *put_2(char *p, unsigned v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static char *put_s(char *p, const char *q) { while (*q) *p++ = *q++; return p; }
static char *put_dec(char *p, uint32_t v) { return p + sprintf(p, "%u", (unsigned)v); }
static int bad_lines, lines;
static char last[256];
static void sd_page_line(const char *s, unsigned n)
{
    unsigned i, q = 0;
    for (i = 0; i < n; i++) q += s[i] == '"';
    lines++;
    if (n > APPEND_MAX || n < 3 || s[n - 3] != '"' || s[n - 2] != '\r' || s[n - 1] != '\n' || (q & 1)) bad_lines++;
    memcpy(last, s, n < 255 ? n : 255); last[n < 255 ? n : 255] = 0;
}
#include "page_csv.inc"
int main(void)
{
    char t[121];
    int i, k, n;
    page_csv(0, 1, 1234567, 3, "alpha", 0, "say \"hi\"", 8);
    if (!strstr(last, ",\"say \"\"hi\"\"\"\r\n")) bad_lines++;
    for (k = 0; k < 20000; k++) {
        n = rand() % 121;
        for (i = 0; i < n; i++) t[i] = rand() % (1 + k % 5) ? 'x' : '"';
        page_csv(k & 1, 2, 2097151, k & 3, k & 4 ? "numeric" : "alpha", k & 1, t, n);
    }
    printf("page_csv: %d lines, %d bad\n", lines, bad_lines);
    return bad_lines != 0;
}
