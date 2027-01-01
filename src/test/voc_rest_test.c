/* A call too short to be played (voc.c START_Q) must not come out at the start of the next one: random AMBE frames,
   1..3 of them, 2 s of nothing, then a normal call. Its sound must be the one it has without the short call before it. */
#include <stdio.h>
#include <string.h>
#include "../vocoder/voc.h"
extern int voc_test_deterministic;
static unsigned seed;
static void frame(char fr[4][24])
{
    int i;
    for (i = 0; i < 96; i++) { seed = seed * 1103515245u + 12345u; ((char *)fr)[i] = (char)((seed >> 16) & 1); }
}
static int drop_at = -1;                 /* the call before is long and dropped after that many blocks (our key-up) */
static int run(int rest, short *pcm, int max)
{
    char fr[4][24];
    int i, b, n = 0;
    short o[24];
    voc_init();
    seed = 99;
    for (i = 0; i < rest; i++) { frame(fr); voc_push_frame(fr); }
    for (b = 0; b < drop_at; b++) voc_block(o, 0);
    if (drop_at >= 0) { voc_drop(); for (b = 0; b < 300; b++) if (voc_block(o, 0)) { printf("played after the drop\n"); return -1; } }
    else for (b = 0; b < 4000; b++) if (voc_block(o, 0)) { printf("the short call played\n"); return -1; }
    seed = 7;
    for (b = 0; b < 3000; b++) {
        if (b < 1200 && b % 120 == 0) for (i = 0; i < 3; i++) { frame(fr); voc_push_frame(fr); }
        if (voc_block(o, 0) && n + 24 <= max) { memcpy(pcm + n, o, sizeof o); n += 24; }
    }
    return n;
}
int main(void)
{
    static short a[80000], c[80000];
    int rest, bad = 0, na;
    voc_test_deterministic = 1;
    na = run(0, a, 80000);
    for (rest = 1; rest <= 3; rest++) {
        int n = run(rest, c, 80000), ok = n == na && !memcmp(a, c, (size_t)n * 2);
        printf("%d frame(s) before: %d samples, alone %d: %s\n", rest, n, na, ok ? "same" : "WRONG");
        bad += !ok;
    }
    {   int k = 0, n;
        for (drop_at = 0; drop_at < 700; drop_at += 7) { n = run(12, c, 80000); k += n != na || memcmp(a, c, (size_t)n * 2); }
        printf("12 frames dropped at 100 points: %d wrong\n", k); bad += k != 0;
    }
    puts(bad ? "FAILED" : "all passed");
    return bad != 0;
}
