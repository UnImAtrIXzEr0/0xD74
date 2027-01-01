/* Host test for the DMR talker alias (ETSI TS 102 361-2, 5.4.3): src/dmr_rx.c emb_lc -> dmr_rx_ta_cb, src/arm/dmr_ta.h.
 *   ./dmr_ta_test                          the checks below, PASS / FAILED
 *   ./dmr_ta_test wave out.wav fmt text [every [text2]]
 *                                          a call from a repeater (BS syncs, both slots) as 48 kHz baseband for hook_sim:
 *                                          ID 2621234 to TG 262, its alias text in format fmt (0 7-bit, 1 ISO 8-bit,
 *                                          2 UTF-8, 3 UTF-16BE; +4: the length counts octets) in every second superframe
 *                                          (every = 2: LC, block, LC, block ..., as MMDVMHost does; 5: an LC, then four
 *                                          blocks in a row), from the middle of the call on text2
 *   ./dmr_ta_mmdvm_check | ./dmr_ta_test mmdvm
 *                                          texts as MMDVMHost's own classes put them on the air, read here
 *   ./dmr_ta_test listen in48k.wav [-]     every LC and alias block of a recording (FM demodulated, 48 kHz; -: inverted)
 * The alias LCs are coded by dmr_tx's embedded-LC coder (which mmdvm_check holds against MMDVMHost's): FLCO 4..7, FID 0,
 * the block's 7 octets where a voice LC has its service options, destination and source.
 *   1. every length of every format, blocks in order: whole with the last block needed, not before
 *   2. the blocks in any order
 *   3. umlauts and other characters outside ASCII; a UTF-8 length in octets
 *   4. over the air coding, with one bit error in each row; random errors: blocks lost, wrong blocks
 *   5. another text from the same caller: never a mixture; another caller: the text is gone
 *   6. what is not an alias (GPS info, another feature set) stays out, a voice LC still comes through
 *   7. callsign and name from alias and database (dmr_ta_names) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dmr_rx.c"
#include "../dmr_tx.h"
#include "../arm/dmr_ta.h"

static uint32_t seed = 4711;
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
static void voice(void *c, char d[49]) { (void)c; memset(d, 0, 49); }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

/* ---- the sender: n characters (Unicode) as an alias in format fmt -> blk (28 octets); returns the blocks used (1..4).
   octets: the length field counts octets (UTF-8 only differs) */
static void bits(uint8_t *b, int *pos, unsigned v, int n) { while (n--) { if (v >> n & 1) b[*pos >> 3] |= (uint8_t)(0x80 >> (*pos & 7)); ++*pos; } }
static int ta_enc(int fmt, const unsigned *cp, int n, int octets, uint8_t blk[28])
{
    int pos = 0, i, len = n;
    memset(blk, 0, 28);
    if (fmt == 2 && octets) for (len = 0, i = 0; i < n; i++) len += cp[i] < 0x80 ? 1 : cp[i] < 0x800 ? 2 : 3;
    bits(blk, &pos, (unsigned)fmt, 2); bits(blk, &pos, (unsigned)len, 5);
    if (fmt) pos = 8;
    for (i = 0; i < n; i++) {
        unsigned c = cp[i];
        if (fmt == 0) bits(blk, &pos, c & 0x7F, 7);
        else if (fmt == 1) bits(blk, &pos, c & 0xFF, 8);
        else if (fmt == 3) bits(blk, &pos, c & 0xFFFF, 16);
        else if (c < 0x80) bits(blk, &pos, c, 8);
        else if (c < 0x800) { bits(blk, &pos, 0xC0 | c >> 6, 8); bits(blk, &pos, 0x80 | (c & 0x3F), 8); }
        else { bits(blk, &pos, 0xE0 | c >> 12, 8); bits(blk, &pos, 0x80 | (c >> 6 & 0x3F), 8); bits(blk, &pos, 0x80 | (c & 0x3F), 8); }
        if (pos > 224) { fprintf(stderr, "alias too long for format %d\n", fmt); exit(2); }
    }
    return (pos + 55) / 56;
}
static int utf8_cps(const char *s, unsigned *cp, int max)
{
    int n = 0;
    while (*s && n < max) {
        unsigned c = (uint8_t)*s++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3Fu >> more;
        while (more-- && (*s & 0xC0) == 0x80) c = c << 6 | ((uint8_t)*s++ & 0x3F);
        cp[n++] = c;
    }
    return n;
}
static int ascii_enc(int fmt, const char *s, uint8_t blk[28])
{
    unsigned cp[40];
    return ta_enc(fmt & 3, cp, utf8_cps(s, cp, 40), fmt & 4, blk);
}
/* the embedded LC (128 bits as sent) of an LC with opcode flco and the 7 octets d, by dmr_tx */
static void emb_make(int flco, const uint8_t d[7], uint8_t emb[128])
{
    static dmr_tx_t t;
    memset(&t, 0, sizeof t);
    t.flco = flco; t.svc = d[0];
    t.dst = (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3]; t.src = (uint32_t)d[4] << 16 | (uint32_t)d[5] << 8 | d[6];
    t.cc = 1; t.dup = 1; t.n_hdr = 1; t.n_term = 1; t.voice = voice;
    dmr_tx_start(&t);
    memcpy(emb, t.emb, 128);
}

/* ---- the receiver ---- */
static dmr_rx_t rx;
static struct { int n, blk; uint8_t d[7]; } got;
static int got_lc;
static void on_ta(void *c, uint32_t ts, int blk, const unsigned char *d) { (void)c; (void)ts; got.n++; got.blk = blk; memcpy(got.d, d, 7); }
static void on_lc(void *c, int dt, int flco, int fid, uint32_t dst, uint32_t src) { (void)c; (void)dt; (void)flco; (void)fid; (void)dst; (void)src; got_lc++; }
static int air(const uint8_t e[128]) { got.n = 0; got_lc = 0; memcpy(rx.emb[0], e, 128); emb_lc(&rx, 0, 0); return got.n; }

static void rand_text(char *s, int n) { int i; for (i = 0; i < n; i++) s[i] = (char)(33 + rnd() % 94); s[n] = 0; }   /* no spaces: none to trim */

static int wave(int argc, char **argv);
/* stdin: the lines of dmr_ta_mmdvm_check (block, blocks, 128 embedded bits in hex, tab, the text in UTF-8): each block
   through emb_lc, each text put together; it has to read as the text with the display's characters */
static int mmdvm(void)
{
    static dmr_ta_t a;
    char line[256], want[64];
    unsigned cp[40];
    int texts = 0;
    dmr_rx_init(&rx, 0, 0, 0); dmr_rx_ta_cb = on_ta; rx.lc_cb = on_lc; lc_tables();
    while (fgets(line, sizeof line, stdin)) {
        uint8_t e[128];
        int blk, cnt, off = 0, i, n, k = 0;
        char *tab = strchr(line, '\t');
        if (!tab || sscanf(line, "%d %d %n", &blk, &cnt, &off) < 2 || tab - (line + off) != 32) { printf("FAIL: line \"%s\"\n", line); return 1; }
        for (i = 0; i < 128; i++) {
            char h = line[off + i / 4];
            int v = h <= '9' ? h - '0' : h - 'A' + 10;
            e[i] = (uint8_t)(v >> (3 - (i & 3)) & 1);
        }
        tab[strcspn(tab, "\r\n")] = 0;
        if (blk == 0) memset(&a, 0, sizeof a);
        CHECK(air(e) == 1 && got.blk == blk && !got_lc, "MMDVMHost's block %d of \"%s\" not read", blk, tab + 1);
        n = dmr_ta_put(&a, 1, got.blk, got.d);
        CHECK(n == (blk == cnt - 1), "MMDVMHost's \"%s\": block %d of %d says %d", tab + 1, blk, cnt, n);
        if (blk != cnt - 1) continue;
        n = utf8_cps(tab + 1, cp, 40);
        for (i = 0; i < n; i++) k = dmr_ta_chr(want, k, cp[i]);
        want[k] = 0;
        CHECK(!strcmp(a.txt, want), "MMDVMHost's \"%s\" read as \"%s\", not \"%s\"", tab + 1, a.txt, want);
        printf("   \"%s\" (%d block%s) -> \"%s\"\n", tab + 1, cnt, cnt > 1 ? "s" : "", a.txt);
        texts++;
    }
    CHECK(texts >= 10, "only %d texts", texts);
    printf(fails ? "FAILED (%d)\n" : "PASS: %d texts from MMDVMHost\n", fails ? fails : texts);
    return fails != 0;
}
/* a recording (48 kHz baseband, as hook_sim takes it; "-" after it: inverted): every LC and alias block in it */
static uint32_t l_src[2];
static dmr_ta_t l_ta;
static void l_lc(void *c, int dt, int flco, int fid, uint32_t dst, uint32_t src)
{
    dmr_rx_t *r = c;
    printf("%8.3f s  LC (%s) FLCO %d FID %d: %u -> %u\n", r->lc_ts / 48000.0, dt == 1 ? "header or embedded" : "terminator", flco, fid, src, dst);
    l_src[0] = src;
}
static void l_ta_cb(void *c, uint32_t ts, int blk, const unsigned char *d)
{
    int chg = dmr_ta_put(&l_ta, l_src[0], blk, d);
    (void)c;
    printf("%8.3f s  talker alias %s %d: %02X %02X %02X %02X %02X %02X %02X", ts / 48000.0, blk ? "block" : "header, format", blk ? blk : d[0] >> 6,
           d[0], d[1], d[2], d[3], d[4], d[5], d[6]);
    if (!blk) printf(" (length %d)", d[0] >> 1 & 31);
    if (chg) printf("  -> \"%s\"", l_ta.txt);
    printf("\n");
}
static int listen(int argc, char **argv)
{
    static dmr_rx_t r;
    FILE *in = argc > 2 ? fopen(argv[2], "rb") : 0;
    int inv = argc > 3 && argv[3][0] == '-', i;
    char id[4]; uint32_t sz;
    int16_t b[24];
    size_t n;
    if (!in) { fprintf(stderr, "usage: dmr_ta_test listen in48k.wav [-]\n"); return 2; }
    fseek(in, 12, SEEK_SET);
    for (;;) {
        if (fread(id, 1, 4, in) != 4 || fread(&sz, 4, 1, in) != 1) { fprintf(stderr, "no data chunk\n"); return 2; }
        if (!memcmp(id, "data", 4)) break;
        fseek(in, sz, SEEK_CUR);
    }
    dmr_rx_init(&r, 0, 0, &r); r.lc_cb = l_lc; dmr_rx_ta_cb = l_ta_cb;
    while ((n = fread(b, 2, 24, in)) > 0) {
        if (inv) for (i = 0; i < (int)n; i++) b[i] = (int16_t)-b[i];
        dmr_rx_process(&r, b, (int)n);
    }
    printf("syncs: voice %u, data %u; voice bursts %u; embedded LCs read %u, not read %u\n", r.n_sync_voice, r.n_sync_data, r.n_voice_bursts,
           r.n_elc_ok, r.n_elc_bad);
    return 0;
}
int main(int argc, char **argv)
{
    static const int maxlen[4] = { 31, 27, 27, 13 };
    dmr_ta_t a;
    uint8_t blk[28], e[128];
    char s[40], t[40];
    int fmt, n, i, k, nb;
    if (argc > 1 && !strcmp(argv[1], "wave")) return wave(argc, argv);
    if (argc > 1 && !strcmp(argv[1], "mmdvm")) return mmdvm();
    if (argc > 1 && !strcmp(argv[1], "listen")) return listen(argc, argv);
    dmr_rx_init(&rx, 0, 0, 0); dmr_rx_ta_cb = on_ta; rx.lc_cb = on_lc; lc_tables();

    /* 1 */
    for (fmt = 0; fmt < 4; fmt++) for (n = 1; n <= maxlen[fmt]; n++) for (k = 0; k < 20; k++) {
        rand_text(s, n);
        nb = ascii_enc(fmt, s, blk);
        memset(&a, 0, sizeof a);
        for (i = 0; i < nb; i++) {
            int r = dmr_ta_put(&a, 1, i, blk + 7 * i);
            CHECK(r == (i == nb - 1), "format %d, %d characters: block %d of %d says %d", fmt, n, i, nb, r);
        }
        CHECK(!strcmp(a.txt, s), "format %d, %d characters: \"%s\" read as \"%s\"", fmt, n, s, a.txt);
    }
    printf("1. every length of the four formats: done\n");

    /* 2 */
    for (fmt = 0; fmt < 4; fmt++) for (k = 0; k < 24; k++) {
        static const uint8_t perm[24][4] = { {0,1,2,3},{0,1,3,2},{0,2,1,3},{0,2,3,1},{0,3,1,2},{0,3,2,1},{1,0,2,3},{1,0,3,2},{1,2,0,3},{1,2,3,0},{1,3,0,2},{1,3,2,0},
                                              {2,0,1,3},{2,0,3,1},{2,1,0,3},{2,1,3,0},{2,3,0,1},{2,3,1,0},{3,0,1,2},{3,0,2,1},{3,1,0,2},{3,1,2,0},{3,2,0,1},{3,2,1,0} };
        int whole = 0;
        rand_text(s, maxlen[fmt]);
        nb = ascii_enc(fmt, s, blk);
        memset(&a, 0, sizeof a);
        for (i = 0; i < 4; i++) {
            int r = dmr_ta_put(&a, 1, perm[k][i], blk + 7 * perm[k][i]);
            whole += r;
            CHECK(r == (i == 3), "format %d, order %d: step %d says %d", fmt, k, i, r);
        }
        CHECK(whole == 1 && !strcmp(a.txt, s), "format %d, order %d: \"%s\" read as \"%s\"", fmt, k, s, a.txt);
    }
    printf("2. the blocks in every order: done\n");

    /* 3 */
    for (fmt = 1; fmt < 8; fmt++) {
        static const char *in[] = { "J\xC3\xB6rg M\xC3\xBC\xC3\x9Fig", "\xC3\x84\xC3\x96\xC3\x9C \xC3\xA4", "Ren\xC3\xA9", "DL1ABC \xC5\x81uk" };
        static const char *out[] = { "Joerg Muessig", "AeOeUe ae", "Ren?", "DL1ABC ?uk" };
        if ((fmt & 4) && (fmt & 3) != 2) continue;
        if (!(fmt & 3)) continue;
        for (k = 0; k < 4; k++) {
            if ((fmt & 3) == 1 && k == 3) continue;                    /* not in ISO 8859-1 */
            nb = ascii_enc(fmt, in[k], blk);
            memset(&a, 0, sizeof a);
            for (i = 0; i < nb; i++) dmr_ta_put(&a, 1, i, blk + 7 * i);
            CHECK(!strcmp(a.txt, out[k]), "format %d: text %d read as \"%s\", not \"%s\"", fmt, k, a.txt, out[k]);
        }
    }
    {   /* a control character is a space, trailing spaces go, a NUL ends the text, an empty alias is none */
        unsigned cp[8] = { 'A', 9, 'B', ' ', ' ', 0, 'X', 'Y' };
        for (fmt = 0; fmt < 4; fmt++) {
            nb = ta_enc(fmt, cp, 8, 0, blk); memset(&a, 0, sizeof a);
            for (i = 0; i < nb; i++) dmr_ta_put(&a, 1, i, blk + 7 * i);
            CHECK(!strcmp(a.txt, "A B"), "format %d: \"A<tab>B  <NUL>XY\" read as \"%s\"", fmt, a.txt);
            nb = ta_enc(fmt, cp, 0, 0, blk); memset(&a, 0, sizeof a);
            CHECK(nb == 1 && !dmr_ta_put(&a, 1, 0, blk) && !a.txt[0], "format %d: an empty alias gave a text", fmt);
        }
    }
    {   /* a length beyond what four blocks hold: what they hold */
        unsigned cp[31];
        for (i = 0; i < 31; i++) cp[i] = (unsigned)('A' + i % 26);
        ta_enc(1, cp, 27, 0, blk); blk[0] = (uint8_t)(1 << 6 | 31 << 1); memset(&a, 0, sizeof a);
        for (i = 0; i < 4; i++) dmr_ta_put(&a, 1, i, blk + 7 * i);
        CHECK(strlen(a.txt) == 27, "8-bit alias with length 31: %d characters", (int)strlen(a.txt));
        ta_enc(3, cp, 13, 0, blk); blk[0] = (uint8_t)(3 << 6 | 31 << 1); memset(&a, 0, sizeof a);
        for (i = 0; i < 4; i++) dmr_ta_put(&a, 1, i, blk + 7 * i);
        CHECK(strlen(a.txt) == 13, "16-bit alias with length 31: %d characters", (int)strlen(a.txt));
    }
    printf("3. characters outside ASCII, odd lengths: done\n");

    /* 4 */
    {
        int lost = 0, wrong = 0, total = 0, okr = 0;
        static const int pm[] = { 10, 25, 50, 80 };
        for (k = 0; k < 300; k++) {
            rand_text(s, 1 + (int)(rnd() % 31));
            nb = ascii_enc(0, s, blk);
            memset(&a, 0, sizeof a);
            for (i = 0; i < nb; i++) {
                int j;
                emb_make(4 + i, blk + 7 * i, e);
                CHECK(air(e) == 1 && got.blk == i && !memcmp(got.d, blk + 7 * i, 7) && !got_lc, "block %d over the air, clean", i);
                for (j = 0; j < 7; j++) e[j + 8 * (rnd() % 16)] ^= 1;
                CHECK(air(e) == 1 && got.blk == i && !memcmp(got.d, blk + 7 * i, 7), "block %d over the air, one error a row", i);
                dmr_ta_put(&a, 1, got.blk, got.d);
            }
            CHECK(!strcmp(a.txt, s), "over the air: \"%s\" read as \"%s\"", s, a.txt);
        }
        for (k = 0; k < 4; k++) {
            okr = 0;
            for (n = 0; n < 50000; n++) {
                int b = (int)(rnd() % 4), j;
                for (j = 0; j < 7; j++) blk[j] = (uint8_t)rnd();
                emb_make(4 + b, blk, e);
                for (j = 0; j < 128; j++) e[j] ^= rnd() % 1000 < (uint32_t)pm[k];
                total++;
                if (!air(e)) lost++;
                else if (got.blk != b || memcmp(got.d, blk, 7)) wrong++;
                else okr++;
            }
            printf("   BER %4.1f %%: %5.1f %% of the blocks come through\n", pm[k] / 10.0, okr / 500.0);
        }
        printf("4. over the air: %d wrong blocks of %d (%d lost)\n", wrong, total, lost);
        CHECK(wrong <= 2, "wrong blocks");
    }

    /* 5 */
    {
        uint8_t b2[28];
        int mixed = 0;
        for (k = 0; k < 2000; k++) {
            char s2[40];
            int nb2, j;
            rand_text(s, 8 + (int)(rnd() % 24)); rand_text(s2, 8 + (int)(rnd() % 24));
            nb = ascii_enc(0, s, blk); nb2 = ascii_enc(0, s2, b2);
            memset(&a, 0, sizeof a);
            for (i = 0; i < nb; i++) dmr_ta_put(&a, 7, i, blk + 7 * i);
            for (j = 0; j < 12; j++) {                               /* the new text's blocks in any order, some twice */
                i = (int)(rnd() % (uint32_t)nb2);
                dmr_ta_put(&a, 7, i, b2 + 7 * i);
                if (strcmp(a.txt, s) && strcmp(a.txt, s2)) mixed++;
            }
            for (i = 0; i < nb2; i++) dmr_ta_put(&a, 7, i, b2 + 7 * i);
            if (strcmp(a.txt, s2)) mixed++;
        }
        CHECK(!mixed, "another text from the same caller: %d mixtures or old texts", mixed);
        nb = ascii_enc(0, "DL1ABC Alex", blk); memset(&a, 0, sizeof a);
        for (i = 0; i < nb; i++) dmr_ta_put(&a, 7, i, blk + 7 * i);
        CHECK(!dmr_ta_put(&a, 7, 1, blk + 7) && !strcmp(a.txt, "DL1ABC Alex"), "the same block again changed something");
        CHECK(!dmr_ta_put(&a, 8, 1, blk + 7) && !a.txt[0] && a.src == 8, "another caller: the text stayed (\"%s\")", a.txt);
        CHECK(dmr_ta_put(&a, 8, 0, blk) == 1 && !strcmp(a.txt, "DL1ABC Alex"), "another caller: his alias \"%s\"", a.txt);
        printf("5. another text, another caller: done\n");
    }

    /* 6 */
    {
        uint8_t d[7] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE };
        emb_make(8, d, e);  CHECK(!air(e) && !got_lc, "GPS info (FLCO 8) came out");
        emb_make(0, d, e);  CHECK(!air(e) && got_lc == 1, "a group voice LC: alias %d, LC %d", got.n, got_lc);
        emb_make(3, d, e);  CHECK(!air(e) && got_lc == 1, "a private voice LC: alias %d, LC %d", got.n, got_lc);
        for (i = 4; i < 8; i++) { emb_make(i, d, e); CHECK(air(e) == 1 && got.blk == i - 4 && !got_lc, "FLCO %d", i); }
        /* another feature set: the FID is LC octet 1, which dmr_tx always sends as 0: code the LC here */
        {
            uint8_t lc[9] = { 4, 0x10, 1, 2, 3, 4, 5, 6, 7 }, dd[128];
            int crc = 0, r, b = 0, j;
            static const uint8_t rg[7][2] = { {0, 11}, {16, 27}, {32, 42}, {48, 58}, {64, 74}, {80, 90}, {96, 106} };
            for (j = 0; j < 9; j++) crc += lc[j];
            crc %= 31; memset(dd, 0, 128);
            dd[106] = crc & 1; dd[90] = crc >> 1 & 1; dd[74] = crc >> 2 & 1; dd[58] = crc >> 3 & 1; dd[42] = crc >> 4 & 1;
            for (r = 0; r < 7; r++) for (j = rg[r][0]; j < rg[r][1]; j++, b++) dd[j] = lc[b >> 3] >> (7 - (b & 7)) & 1;
            for (j = 0; j < 112; j += 16) {
                uint8_t *q = dd + j;
                q[11] = q[0] ^ q[1] ^ q[2] ^ q[3] ^ q[5] ^ q[7] ^ q[8]; q[12] = q[1] ^ q[2] ^ q[3] ^ q[4] ^ q[6] ^ q[8] ^ q[9];
                q[13] = q[2] ^ q[3] ^ q[4] ^ q[5] ^ q[7] ^ q[9] ^ q[10]; q[14] = q[0] ^ q[1] ^ q[2] ^ q[4] ^ q[6] ^ q[7] ^ q[10];
                q[15] = q[0] ^ q[2] ^ q[5] ^ q[6] ^ q[8] ^ q[9] ^ q[10];
            }
            for (j = 0; j < 16; j++) dd[j + 112] = dd[j] ^ dd[j + 16] ^ dd[j + 32] ^ dd[j + 48] ^ dd[j + 64] ^ dd[j + 80] ^ dd[j + 96];
            for (j = 0, b = 0; j < 128; j++) { e[j] = dd[b]; b += 16; if (b > 127) b -= 127; }
            n = (int)rx.n_elc_ok;
            CHECK(!air(e) && !got_lc && (int)rx.n_elc_ok == n + 1, "FLCO 4 of feature set 0x10 came out (or was not read at all)");
            lc[1] = 0;
        }
        printf("6. what is no alias: done\n");
    }

    /* 7 */
    {
        static const struct { const char *ta, *dbc, *dbn, *call, *name; } c[] = {
            { "", "DL1ABC", "Alex", "DL1ABC", "Alex" },                 /* no alias: the database */
            { "", 0, 0, 0, 0 },                                         /* neither: the ID */
            { "DL1ABC Alex", 0, 0, "DL1ABC", "Alex" },                  /* no database: the alias */
            { "dl1abc Alex JO62", "", "", "DL1ABC", "Alex JO62" },
            { "DL1ABC Alex JO62", "DL1ABC", "Alexander", "DL1ABC", "Alex JO62" },   /* both: the sender's own words */
            { "DL1ABC", "DL1ABC", "Alex", "DL1ABC", "Alex" },           /* the alias has no name: the database's */
            { "DL1ABC", 0, 0, "DL1ABC", 0 },
            { "DO9XYZ Kim", "DL1ABC", "Alex", "DL1ABC", "DO9XYZ Kim" }, /* another callsign than the ID's: all of it is shown */
            { "Alex Berlin", "DL1ABC", "Alexander", "DL1ABC", "Alex Berlin" },
            { "Alex Berlin", 0, 0, 0, "Alex Berlin" },                  /* no callsign anywhere: the ID and the text */
            { "Fire 12", 0, 0, 0, "Fire 12" },
            { "DL1ABC/P Alex", 0, 0, "DL1ABC/P", "Alex" },
            { "DL1ABC-7,Alex", 0, 0, "DL1ABC-7", "Alex" },
            { "2E0ABC Sam", 0, 0, "2E0ABC", "Sam" },
            { "M17", 0, 0, "M17", 0 },                                  /* looks like a callsign: so be it */
            { "DL1ABCDEF Alex", 0, 0, 0, "DL1ABCDEF Alex" },            /* 9 characters: no callsign field holds that */
            { "262 Alex", 0, 0, 0, "262 Alex" },                        /* digits alone */
        };
        for (k = 0; k < (int)(sizeof c / sizeof c[0]); k++) {
            const char *call, *name;
            char buf[9];
            dmr_ta_names(c[k].ta, c[k].dbc, c[k].dbn, buf, &call, &name);
            CHECK((!call) == (!c[k].call) && (!call || !strcmp(call, c[k].call)) && (!name) == (!c[k].name) && (!name || !strcmp(name, c[k].name)),
                  "alias \"%s\", database \"%s\" \"%s\": \"%s\" \"%s\"", c[k].ta, c[k].dbc ? c[k].dbc : "-", c[k].dbn ? c[k].dbn : "-",
                  call ? call : "-", name ? name : "-");
        }
        printf("7. callsign and name: done\n");
    }
    (void)t;
    printf(fails ? "FAILED (%d)\n" : "PASS\n", fails);
    return fails != 0;
}

/* ---- a call with its alias as baseband ---- */
static void wav_write(const char *fn, const int16_t *x, long n)
{
    FILE *f = fopen(fn, "wb");
    uint32_t data = (uint32_t)(n * 2), riff = 36 + data, sr = 48000, br = 96000, sz16 = 16;
    uint16_t pcm = 1, ch = 1, ba = 2, bps = 16;
    if (!f) { perror(fn); exit(2); }
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&sz16, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    fwrite(x, 2, (size_t)n, f);
    fclose(f);
}
static int wave(int argc, char **argv)
{
    static dmr_tx_t t;
    static int16_t x[48000 * 12 + 24];
    uint8_t blk[2][28], lc[128], e[128];
    int nb[2], fmt, every, sf = -1, last = 0, which = 0, nxt = 0;
    long m = 0, secs = 10;
    if (argc < 5) { fprintf(stderr, "usage: dmr_ta_test wave out.wav fmt text [every [text2]]\n"); return 2; }
    fmt = atoi(argv[3]); every = argc > 5 && atoi(argv[5]) >= 1 ? atoi(argv[5]) : 2;   /* 1: no alias at all */
    nb[0] = ascii_enc(fmt, argv[4], blk[0]);
    nb[1] = argc > 6 ? ascii_enc(fmt, argv[6], blk[1]) : 0;
    if (getenv("TA_SVC")) t.svc = (int)strtol(getenv("TA_SVC"), 0, 0);     /* service options, 0x40: an encrypted call */
    t.src = 2621234; t.dst = 262; t.flco = 0; t.cc = 1; t.dup = 2; t.bs_sync = 1; t.n_hdr = 3; t.n_term = 2; t.voice = voice; t.amp = 3000;
    dmr_tx_start(&t);
    memcpy(lc, t.emb, 128);
    memset(x, 0, 2 * 4800); m = 4800;                                    /* 100 ms of nothing first */
    while (m < 48000L * (secs + 1)) {
        if (m >= 48000L * secs && !t.stop_req) dmr_tx_stop(&t);
        if (t.phase == DMR_TX_VOICE && t.vburst == 1 && !last) {        /* burst A is out: what this superframe embeds */
            sf++;
            if (nb[1] && m > 48000L * secs / 2 && !which) { which = 1; nxt = 0; }
            if (sf % every) {
                emb_make(4 + nxt, blk[which] + 7 * nxt, e); memcpy(t.emb, e, 128);
                nxt = (nxt + 1) % nb[which];
            } else memcpy(t.emb, lc, 128);
        }
        last = t.phase == DMR_TX_VOICE && t.vburst == 1;
        dmr_tx_render(&t, x + m, 24); m += 24;
    }
    wav_write(argv[2], x, m);
    printf("%s: %ld s, alias \"%s\" in %d block(s), format %d%s\n", argv[2], m / 48000, argv[4], nb[0], fmt & 3, fmt & 4 ? ", length in octets" : "");
    return 0;
}
