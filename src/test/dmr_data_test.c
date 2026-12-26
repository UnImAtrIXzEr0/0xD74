/* src/arm/dmr_data.c: DMR data header, IPv4/UDP, CRCs and the LRRP report. ./dmr_data_test -> PASS
 * Checksums against packets heard on air (the vectors of ok-dmrlib's tests), everything else against a decoder written
 * from the standard. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../arm/dmr_data.c"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static int hex(const char *s, uint8_t *o) { int n = 0; unsigned v; while (sscanf(s + 2 * n, "%2x", &v) == 1) o[n++] = (uint8_t)v; return n; }
static uint32_t be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }

/* bitwise CRC-32 straight from B.3.9: message polynomial times x^32, divided */
static uint32_t crc32_ref(const uint8_t *p, int n)
{
    uint32_t r = 0;
    int i;
    for (i = 0; i < 8 * n + 32; i++) {
        int byte = (i >> 3) ^ 1, bit = i < 8 * n ? p[byte] >> (7 - (i & 7)) & 1 : 0, top = (int)(r >> 31);
        r = r << 1 | (uint32_t)bit;
        if (top) r ^= 0x04C11DB7u;
    }
    return r;
}
static uint32_t ones(const uint8_t *p, int n, uint32_t s) { int i; for (i = 0; i < n; i++) s += (uint32_t)p[i] << (i & 1 ? 0 : 8); while (s > 0xFFFF) s = (s >> 16) + (s & 0xFFFF); return s; }

int main(void)
{
    uint8_t b[64], o[33 * 12], l[DD_LRRP_LEN], pl[300];
    int n, i, k;
    /* on air: an LRRP report in IP/UDP 4001 (CRC-32 82616528, low byte first), a header */
    n = hex("45000038fb410000401125490c23380b0d0008fd0fa10fa10024276a0d1a22047fffffff694728710f0a522c2d82534e6c0048564770402b", b);
    CHECK(n == 56 && dd_crc_packet(b, n) == 0x28656182u && crc32_ref(b, n) == 0x28656182u);
    CHECK(fold(sum16(0, b, 20)) == 0 && fold(sum16(sum16(17 + 36, b + 12, 8), b + 20, 36)) == 0);
    hex("023a2337fc2337fe820081a3", b);
    CHECK(dd_crc_header(b) == 0x81A3u);
    /* LRRP: published examples (12.345345 N 24.668866 E; 33 45' N 84 23' W), the corners */
    CHECK(dd_lrrp(7407207, 14801320, l) == 19 && !memcmp(l, "\x0D\x11\x22\x04\0\0\0\x01\x51", 9) && l[17] == 10 && l[18] == 0);
    CHECK(abs((int)(be(l + 9, 4) - 0x118ECD8Du)) < 100 && abs((int)(be(l + 13, 4) - 0x118AD47Bu)) < 100);
    dd_lrrp(33 * 600000 + 450000, -(84 * 600000 + 230000), l); CHECK(be(l + 9, 4) == 0x30000000u && be(l + 13, 4) == 0xC3FE7BA3u);
    dd_lrrp(54000000, 108000000, l); CHECK(be(l + 9, 4) == 0x7FFFFFFFu && be(l + 13, 4) == 0x7FFFFFFFu);
    dd_lrrp(-54000000, -108000000, l); CHECK(be(l + 9, 4) == 0xFFFFFFFFu && be(l + 13, 4) == 0x80000001u);
    dd_lrrp(0, 0, l); CHECK(be(l + 9, 4) == 0 && be(l + 13, 4) == 0);
    for (k = 0; k < 200000; k++) {
        int32_t la = (int32_t)((rand() / (double)RAND_MAX * 2 - 1) * 54000000), lo = (int32_t)((rand() / (double)RAND_MAX * 2 - 1) * 108000000);
        double x, y;
        dd_lrrp(la, lo, l);
        x = (double)(be(l + 9, 4) & 0x7FFFFFFF) * 54000000.0 / 2147483648.0; if (l[9] & 0x80) x = -x;
        y = (double)(int32_t)be(l + 13, 4) * 108000000.0 / 2147483648.0;
        if (x - la > .1 || la - x > .1 || y - lo > .1 || lo - y > .1) { printf("FAIL: %d %d -> %f %f\n", la, lo, x, y); if (++fails > 9) return 1; }
    }
    /* packets of every length, taken apart again */
    for (n = 0; n <= 300 - 1; n++) {
        const uint8_t *q = o + 12;
        int bl, pad, len;
        for (i = 0; i < n; i++) pl[i] = (uint8_t)rand();
        memset(o, 0xEE, sizeof o);
        k = dd_udp(0x040027, 0x27F6A1, 4001, 0x1FFFF, pl, n, o, 33);
        bl = (28 + n + 4 + 11) / 12;
        if (bl > 32) { CHECK(k == 0 && o[0] == 0xEE); continue; }
        CHECK(k == 1 + bl && (k == 33 || o[12 * k] == 0xEE));
        pad = o[1] & 15; len = 12 * bl - 4 - pad;
        CHECK(o[0] == 2 && o[1] >> 4 == 4 && be(o + 2, 3) == 0x040027 && be(o + 5, 3) == 0x27F6A1 && o[8] == (0x80 | bl) && !o[9]);
        CHECK(be(o + 10, 2) == dd_crc_header(o) && len == 28 + n && (int)be(q + 2, 2) == len && (int)be(q + 24, 2) == n + 8);
        CHECK(be(q + 12, 4) == 0x0C27F6A1u && be(q + 16, 4) == 0x0C040027u && be(q + 20, 4) == 0x0FA10FA1u && be(q + 4, 2) == 0xFFFF);
        CHECK(ones(q, 20, 0) == 0xFFFF && ones(q + 20, 8 + n, ones(q + 12, 8, 17 + 8 + (uint32_t)n)) == 0xFFFF);
        CHECK(!memcmp(q + 28, pl, (size_t)n));
        for (i = len; i < len + pad; i++) CHECK(!q[i]);
        { uint32_t c = crc32_ref(q, len + pad); CHECK(q[len + pad] == (c & 255) && q[len + pad + 1] == (c >> 8 & 255) && q[len + pad + 2] == (c >> 16 & 255) && q[len + pad + 3] == c >> 24); }
    }
    dd_lrrp(1, 1, l); CHECK(dd_udp(1, 2, DD_LRRP_PORT, 1, l, DD_LRRP_LEN, o, 6) == 6 && dd_udp(1, 2, DD_LRRP_PORT, 1, l, DD_LRRP_LEN, o, 5) == 0);
    CHECK(dd_aprs_id(2621234) == 262999 && dd_aprs_id(2631234) == 262999 && dd_aprs_id(3161234) == 310999 && dd_aprs_id(2351234) == 234999
          && dd_aprs_id(2321234) == 232999 && dd_aprs_id(262123) == 0 && dd_aprs_id(0) == 0 && dd_aprs_id(16777215) == 0 && dd_aprs_id(9990) == 0
          && dd_aprs_id(1234567) == 0);
    printf(fails ? "FAILED (%d)\n" : "PASS\n", fails);
    return fails != 0;
}
