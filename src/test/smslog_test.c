/* SMSLOG=1: the log of our own texts tells the cases apart (src/arm/dmr_sms.c).   ./smslog_test */
#define SMS_LOG 1
#include <stdio.h>
#include <string.h>
#include "../arm/dmr_data.c"
#include "../arm/dmr_sms.c"
#define ME 2631234u
#define BM 262993u
static uint32_t now = 100000; static int ev[256], nev, busy, fails, held;
static uint32_t arg[256];
void ds_log(uint32_t t, int e, uint32_t a) { if (t != now) { printf("clock %u, not %u\n", t, now); fails++; } if (nev < 256) { ev[nev] = e; arg[nev++] = a; } }
int ds_air(const ds_burst_t *b, int n, int pre, uint32_t dst) { (void)b; (void)n; (void)pre; (void)dst; if (held) return 0; busy = 1000; return 1; }
void ds_text(uint32_t s, const char *t, int n) { (void)s; (void)t; (void)n; }
void ds_report(uint32_t d, int ok) { (void)d; (void)ok; }
static void run(int ms) { for (; ms > 0; ms -= 50) { now += 50; if (busy && !(busy -= 50)) ds_air_done(now, 0); ds_tick(now, ME); } }
static int count(int e) { int i, n = 0; for (i = 0; i < nev; i++) n += ev[i] == e; return n; }
static void ck(const char *w, int got, int want) { printf("%-60s %d %s\n", w, got, got == want ? "ok" : "WRONG"); fails += got != want; }
static void answer(uint32_t dst, int code, int spoil)
{
    uint8_t h[12] = { 1, 0x40 }; ds_burst_t o;
    wr24(h + 2, dst); wr24(h + 5, BM); h[9] = (uint8_t)code; header(&o, h);
    if (spoil) memset(o.b, 0x5A, sizeof o.b);
    ds_rx(now, ME, 2, 1, o.dt, o.b);
}
int main(void)
{
    answer(ME, 8, 0); answer(ME + 1, 8, 0);
    ck("nothing of ours on its way: nothing noted", nev, 0);
    held = 1; ds_send(now, BM, "test", 4); run(4000);
    ck("channel busy: not sent", count(DL_SENT), 0); ck("  noted, but not every time", count(DL_HELD) >= 1 && count(DL_HELD) <= 3, 1);
    held = 0; run(1500);
    ck("sent", count(DL_SENT), 1); ck("off the air", count(DL_AIR), 1); ck("snapshots while waiting", count(DL_WAITING) > 0, 1);
    answer(ME, 8, 1); ck("answer with a bad checksum", count(DL_HDR_BAD), 1);
    answer(ME + 1, 8, 0); ck("answer to somebody else", count(DL_HDR_OTHER), 1);
    ck("still waiting", count(DL_END), 0);
    run(3000); ck("no answer in time", count(DL_TIMEOUT), 1); ck("sent again", count(DL_SENT), 2);
    run(1500);
    answer(ME, 1 << 3 | tx[1].ns, 0);
    ck("answer", count(DL_ANSWER), 1); ck("not a stray one", count(DL_STRAY), 0);
    ck("delivered", count(DL_END), 1); ck("  ok", (int)(arg[nev - 1] & 1), 1);
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails != 0;
}
