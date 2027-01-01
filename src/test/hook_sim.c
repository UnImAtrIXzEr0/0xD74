/* Host simulation of the normal-mode DSP hook:
 *   hook_sim in48k.wav usbout48k.wav speaker48k.wav [band]
 * The input recording is fed as the internal FM-discriminator channel of band
 * B (default) or A (int32 = s16 << 16); the other band gets low-level noise.
 * Writes the USB stream (status packets) and the speaker channel after
 * d74_txpack (stock AF simulated as the input at a fixed "volume"). */
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../vocoder/voc.h"

int16_t *d74_process(void *ring, int16_t *src);
extern int sim_release;
extern uint32_t sim_pgst[];
extern uint32_t sim_dd[29], sim_dd_st;   /* hook.c (HOST): the data packet after a DMR call; SIM_DD=block,lat,lon: published there, src from SIM_TXCFG */
/* SIM_TXCFG=kind,flco,slot,dst[,CALL]: the ARM's UR-derived TX target (0x80001F80) for simulated DV key-ups */
extern uint32_t sim_txcfg[16];
#include "../arm/dmr_data.c"
#include "../arm/dmr_sms.c"
/* SIM_SMS=dst,text: a text over DMR as a job (pager_tx.c ds_air), sent by the SIM_DVTX key-up; received data bursts are
   printed and go through dmr_sms.c with the ID SIM_ME */
extern uint8_t sim_sb[];
int ds_air(const ds_burst_t *b, int n, int pre, uint32_t dst)
{
    extern uint32_t sim_page[32];
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) for (int k = 0; k < 26; k++) { uint8_t v = k ? b[i].b[k - 1] : b[i].dt; sim_sb[26 * i + k] = v; sum = sum * 31u + v; }
    sim_page[2] = dst; sim_page[3] = 0x200u | (uint32_t)pre << 16; sim_page[4] = (uint32_t)n; sim_page[5] = sum; sim_page[1] = sim_page[30] = 1; sim_page[0] = 0x50475458u;
    printf("job: %d bursts, %d preambles\n", n, pre);
    return 1;
}
void ds_text(uint32_t src, const char *t, int n) { printf("text from %u: %.*s\n", src, n, t); }
void ds_report(uint32_t dst, int ok) { printf("report %u %d\n", dst, ok); }
static uint32_t sim_ms;
void sim_data(int dt, const uint8_t *b)
{
    printf("data %d\n", dt);
    ds_rx(sim_ms, getenv("SIM_ME") ? (uint32_t)atol(getenv("SIM_ME")) : 0, 0, 1, dt, b);
}
/* an M17 text from the hook, in the chunks the ARM gets: put together by the ARM's own code (src/arm/m17_text.h) */
#include "../arm/m17_text.h"
#include "../arm/m17_pos.h"
#include "../m17.h"
extern void (*sim_m17_chunk)(const uint8_t *);
static void m17_chunk(const uint8_t *c)
{
    static m17_asm_t a;
    char src[12], dst[12], t[M17_ASM_MAX + 1];
    if (!m17_asm(&a, c)) return;
    m17_call_decode(a.src, src); m17_call_decode(a.dst, dst);
    if (a.flags & 4) {   /* the caller's position: the line as ui.c makes it, seen from Berlin (52.52 N, 13.405 E) */
        int32_t la, lo;
        if (!mp_parse(a.raw, a.len, &la, &lo)) { printf("  [arm] M17 position: not read\n"); return; }
        mp_line(la, lo, 1, 31512000, 8043000, t);
        printf("  [arm] M17 position band %d from %s: \"%s\"\n", a.flags & 1, src, t);
        return;
    }
    t[m17_ascii(a.raw, a.len, t, M17_ASM_MAX)] = 0;
    printf("  [arm] M17 %s band %d from %s to %s%s: \"%s\"\n", a.flags & 2 ? "call text" : "text", a.flags & 1, src, dst, a.flags & 8 ? " (cut)" : "", t);
}
extern uint32_t sim_pos[11];   /* hook.c (HOST): the ARM's position block; SIM_POS=block,lat,lon (1/10000 min): published there */
void pos_ysf(int32_t lat, int32_t lon, uint8_t o[20]); void pos_m17(int32_t lat, int32_t lon, uint8_t o[14]);
uint32_t sim_txcfg[16];   /* hook.c (HOST): PTT release seen by the stock DV generator */
void d74_txpack(void *frame_struct, int pingpong);
void dmr_test_channels(int32_t *a, int32_t *b);
void d74_txmod_dv_c(void *obj, int16_t *out, void *in);
void d74_txmod_c(void *obj, int16_t *out, void *in, int flag);

static void wav_hdr(FILE *f, long n)
{
    uint32_t data = (uint32_t)(n * 2), riff = 36 + data, sr = 48000, br = 96000, s16 = 16;
    uint16_t pcm = 1, ch = 1, ba = 2, bps = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&s16, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

/* the stock D-STAR generator's output: +-2453, Gaussian BT 0.5 */
static void stock_dv(int16_t *out, int first, int ms)
{
    static double h[31], line[31];
    static int n, bit;
    if (first) {
        double sum = 0;
        for (int i = 0; i < 31; i++) sum += h[i] = exp(-0.5 * pow((i - 15) / 2.65, 2));    /* sigma = 0.265 bits */
        for (int i = 0; i < 31; i++) { h[i] *= 2453.0 / sum; line[i] = 0; }
        n = 0;
    }
    for (int i = 0; i < 24; i++, n++) {
        double y = 0;
        if (n % 10 == 0) bit = n < 672 + ms * 48 ? n / 10 % 2 : rand() & 1;
        for (int k = 30; k; k--) line[k] = line[k - 1];
        line[0] = n < 672 ? 0 : bit ? 1 : -1;
        for (int k = 0; k < 31; k++) y += h[k] * line[k];
        out[i] = (int16_t)lrint(y);
    }
}

/* a DMR talker alias block from the hook, as the ARM gets it: put together by the ARM's own code (src/arm/dmr_ta.h) */
#include "../arm/dmr_ta.h"
extern void (*sim_dmr_ta)(const uint8_t *);
static void dmr_ta_msg(const uint8_t *c)
{
    static dmr_ta_t a;
    uint32_t src = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
    int chg = dmr_ta_put(&a, src, c[3] >> 1 & 3, c + 4);
    printf("  [arm] DMR talker alias band %d from %u: block %d%s", c[3] & 1, src, c[3] >> 1 & 3, chg ? "" : "\n");
    if (chg) {
        const char *call, *name;
        char buf[9];
        dmr_ta_names(a.txt, 0, 0, buf, &call, &name);
        printf(" -> \"%s\" (callsign \"%s\", name \"%s\")\n", a.txt, call ? call : "", name ? name : "");
    }
}

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: hook_sim in.wav usb.wav spk.wav [A|B]\n"); return 1; }
    int band = (argc > 4 && argv[4][0] == 'A') ? 0 : 1;
    FILE *in = fopen(argv[1], "rb");
    char id[4]; uint32_t sz;
    fseek(in, 12, SEEK_SET);
    for (;;) {
        if (fread(id, 1, 4, in) != 4 || fread(&sz, 4, 1, in) != 1) return 1;
        if (!memcmp(id, "data", 4)) break;
        fseek(in, sz, SEEK_CUR);
    }
    FILE *usb = fopen(argv[2], "wb"), *spkf = fopen(argv[3], "wb");
    wav_hdr(usb, 0); wav_hdr(spkf, 0);
    static int32_t ch[2][24], spk[24];
    dmr_test_channels(ch[0], ch[1]);
    char fs[64]; memset(fs, 0, sizeof fs); *(int32_t **)(fs + 24) = spk;
    int16_t blk[24], o16[24];
    long n = 0;
    int ring;
    /* SIM_DVTX=start,len[,file]: a DV transmission over blocks [start, start+len) with a fake
       stock D-STAR generator (random bits, 10 samples/bit, +-1000); the modulator input is
       written to file (int16 raw) for comparison with the USB TX dump. SIM_STOCK=ms: GMSK at the stock level instead,
       14 ms of carrier, then 1010... for ms milliseconds, then random bits (on the air: 132 ms, 2026-12-30) */
    long dv0 = -1, dvn = 0, nb = 0;
    /* SIM_MIC=file.raw (8 kHz s16): mic for the DV TX, upsampled to 16 kHz floats (+-1) as the TX callback's input */
    static int16_t mic[8000 * 70];
    long nmic = 0, mpos = 0;
    if (getenv("SIM_MIC")) { FILE *mf = fopen(getenv("SIM_MIC"), "rb"); if (mf) { nmic = (long)fread(mic, 2, sizeof mic / 2, mf); fclose(mf); } }
    FILE *dvf = NULL;
    int dvbit = 0, dvph = 0;
    sim_m17_chunk = m17_chunk;
    sim_dmr_ta = dmr_ta_msg;
    if (getenv("SIM_TXCFG")) {
        unsigned k = 0, fl = 0, sl = 2, d = 0; char call[16] = "";
        sscanf(getenv("SIM_TXCFG"), "%u,%u,%u,%u,%15s", &k, &fl, &sl, &d, call);
        if (getenv("SIM_VW")) k |= 1u << 29;
        sim_txcfg[0] = 0x54524D44u; sim_txcfg[1] = k | fl << 8 | sl << 16 | (k == 1 && getenv("SIM_TXCC") ? (uint32_t)atoi(getenv("SIM_TXCC")) << 24 | 1u << 28 : 1u << 24); sim_txcfg[2] = d;
        memset(sim_txcfg + 5, ' ', 12); memcpy(sim_txcfg + 5, call, strlen(call) < 12 ? strlen(call) : 12);
        if (getenv("SIM_SRC")) sim_txcfg[3] = (uint32_t)atol(getenv("SIM_SRC"));   /* DMR / NXDN source ID */
        if (getenv("SIM_M17DST")) {   /* M17 (kind 4): destination text after "M17", as the ARM packs it */
            const char *t = getenv("SIM_M17DST");
            sim_txcfg[2] = sim_txcfg[3] = 0;
            for (int i = 0; i < 8 && t[i]; i++) sim_txcfg[2 + i / 4] |= (uint32_t)(uint8_t)t[i] << (8 * (i & 3));
        }
    }
    /* SIM_PAGE=ric,rate,text: a page job in the shared slot (src/arm/pager_tx.c); SIM_FMTX=start,len[,file]: an FM
       transmission over blocks [start, start+len) (stock FM output silent), the modulator input written to file
       (int16 raw, 48 kHz) */
    long fm0 = -1, fmn = 0; FILE *fmf = NULL;
    if (getenv("SIM_PAGE")) {
        extern uint32_t sim_page[32];
        unsigned ric = 0, rate = 1; char txt[101] = "";
        sscanf(getenv("SIM_PAGE"), "%u,%u,%100[^\n]", &ric, &rate, txt);
        sim_page[0] = 0x50475458u; sim_page[1] = 1; sim_page[30] = getenv("SIM_NOMARK") ? 0 : 1; sim_page[2] = ric; sim_page[3] = rate; sim_page[4] = (uint32_t)strlen(txt);
        memcpy(sim_page + 5, txt, strlen(txt));
    }
    /* SIM_PGST=file[,avail2[,end[,flush]]]: pager hotspot ring (hook.c ps_*): the file's 68-byte batches (pgst_gen),
       written as the ring has room; the second half only from block avail2 on; end = 1 sets the end mark once all are
       written; flush = block at which the ARM's flush mark is set */
    static uint8_t pgst_b[64][68]; int pgst_n = 0; long pgst_av2 = 0, pgst_flush = -1; int pgst_end = 0, pgst_put = 0;
    if (getenv("SIM_PGST")) {
        char fn[256] = ""; FILE *pf;
        sscanf(getenv("SIM_PGST"), "%255[^,],%ld,%d,%ld", fn, &pgst_av2, &pgst_end, &pgst_flush);
        if ((pf = fopen(fn, "rb"))) { while (pgst_n < 64 && fread(pgst_b[pgst_n], 1, 68, pf) == 68) pgst_n++; fclose(pf); }
        sim_pgst[0] = getenv("SIM_PGNOMAGIC") ? 0 : 0x50475354u;
    }
    if (getenv("SIM_FMTX")) {
        char fn[256] = "";
        sscanf(getenv("SIM_FMTX"), "%ld,%ld,%255s", &fm0, &fmn, fn);
        if (fn[0]) fmf = fopen(fn, "wb");
    }
    if (getenv("SIM_DVTX")) {
        char fn[256] = "";
        sscanf(getenv("SIM_DVTX"), "%ld,%ld,%255s", &dv0, &dvn, fn);
        if (fn[0]) dvf = fopen(fn, "wb");
    }
    long pos0 = -1; int pos_la = 0, pos_lo = 0;
    if (getenv("SIM_POS")) sscanf(getenv("SIM_POS"), "%ld,%d,%d", &pos0, &pos_la, &pos_lo);
    long dd0 = -1; int dd_la = 0, dd_lo = 0;
    if (getenv("SIM_DD")) sscanf(getenv("SIM_DD"), "%ld,%d,%d", &dd0, &dd_la, &dd_lo);
    if (getenv("SIM_SMS")) {
        unsigned d = 0; char t[128] = "";
        sscanf(getenv("SIM_SMS"), "%u,%127[^\n]", &d, t);
        ds_send(0, d, t, (int)strlen(t)); ds_tick(0, sim_txcfg[3]);
    }
    while (fread(blk, 2, 24, in) == 24) {
        sim_ms = (uint32_t)(nb / 2);
        if (nb == dd0) {
            uint8_t l[DD_LRRP_LEN]; uint32_t sum = 0;
            int n = dd_lrrp(dd_la, dd_lo, l);
            memset(sim_dd, 0, sizeof sim_dd);
            sim_dd[2] = dd_aprs_id(sim_txcfg[3]); sim_dd[3] = sim_txcfg[3];
            n = dd_udp(sim_dd[2], sim_dd[3], DD_LRRP_PORT, 1, l, n, (uint8_t *)(sim_dd + 4), 8);
            sim_dd[0] = 0x54414444u; sim_dd[1] = 7u | (uint32_t)n << 8;
            for (int i = 0; i < 28; i++) sum += sim_dd[i];
            sim_dd[28] = sum;
        }
        if (nb == pos0) {
            uint8_t b[36] = {0}; uint32_t sum = 0;
            pos_ysf(pos_la, pos_lo, b); pos_m17(pos_la, pos_lo, b + 20);
            memcpy(sim_pos + 1, b, 36);
            for (int i = 1; i < 10; i++) sum += sim_pos[i];
            sim_pos[10] = sum; sim_pos[0] = 0x49534F50u;
        }
        if (nb >= dv0 && nb < dv0 + dvn) {
            sim_release = nb >= dv0 + dvn - (getenv("SIM_REL") ? atol(getenv("SIM_REL")) : 90);
            int16_t tx[24];
            if (getenv("SIM_STOCK")) stock_dv(tx, nb == dv0, atoi(getenv("SIM_STOCK")));
            else for (int i = 0; i < 24; i++) { if (dvph++ % 10 == 0) dvbit = rand() & 1; tx[i] = dvbit ? 1000 : -1000; }
            if (nmic) {
                float in16[8];
                for (int i = 0; i < 8; i++, mpos++) {      /* 16 kHz: linear interpolation of the 8 kHz file */
                    long j = (mpos / 2) % nmic, j1 = (j + 1) % nmic;
                    in16[i] = ((mpos & 1) ? 0.5f * (mic[j] + mic[j1]) : (float)mic[j]) / 32768.0f;
                }
                d74_txmod_dv_c(NULL, tx, in16);
            } else d74_txmod_dv_c(NULL, tx, NULL);
            if (dvf) fwrite(tx, 2, 24, dvf);
            if (pos0 >= 0) { extern int sim_pos_state(void); static int was = -1; int st = sim_pos_state();
                if (st != was) printf("block %ld: position YSF %d, M17 %d; phase YSF %d, M17 %d\n", nb - dv0, st & 1, st >> 1 & 1, st >> 4 & 15, st >> 8);
                was = st; }
        }
        if (pgst_n) {                                  /* the ARM side of the ring */
            while (pgst_put < pgst_n && sim_pgst[1] - sim_pgst[16] < 8u && (pgst_put < (pgst_n + 1) / 2 || nb >= pgst_av2)) {
                memcpy((uint8_t *)sim_pgst + 128 + (sim_pgst[1] % 8u) * 68u, pgst_b[pgst_put++], 68);
                sim_pgst[1]++;
            }
            if (pgst_end && pgst_put == pgst_n) sim_pgst[2] = sim_pgst[1];
            if (nb == pgst_flush) sim_pgst[3] = sim_pgst[1];
        }
        if (nb >= fm0 && nb < fm0 + fmn) {
            int16_t tx[24] = {0};
            d74_txmod_c(NULL, tx, NULL, 0);
            if (fmf) fwrite(tx, 2, 24, fmf);
        }
        if (getenv("SIM_SLEEP")) {                      /* battery saver asleep from block n for m blocks */
            extern int sim_asleep; long a = 0, m = 0;
            sscanf(getenv("SIM_SLEEP"), "%ld,%ld", &a, &m);
            sim_asleep = nb >= a && nb < a + m;
        }
        nb++;
        for (int i = 0; i < 24; i++) {
            ch[band][i] = -((int32_t)blk[i] << 16);   /* internal channel is inverted vs Detect */
            {   /* other band: quiet by default; SIM_OTHER=N gives uniform +/-N discriminator noise (open FM squelch) */
                static int other = -1;
                if (other < 0) other = getenv("SIM_OTHER") ? atoi(getenv("SIM_OTHER")) : 200;
                ch[1 - band][i] = ((rand() % (2 * other + 1)) - other) << 16;
            }
            spk[i] = (int32_t)blk[i] * 4000;          /* stock AF at some volume */
        }
        fwrite(d74_process(&ring, blk), 2, 24, usb);
        d74_txpack(fs, 0);
        for (int i = 0; i < 24; i++) o16[i] = (int16_t)(spk[i] >> 16);
        fwrite(o16, 2, 24, spkf);
        n += 24;
    }
    wav_hdr(usb, n); wav_hdr(spkf, n); fclose(usb); fclose(spkf);
    if (dvf) fclose(dvf);
    if (getenv("SIM_PAGE") || getenv("SIM_SMS")) { extern uint32_t sim_page_st, sim_page_ops;
        printf("page status %08x, key requests %u, done messages %u\n", sim_page_st, sim_page_ops & 0xFFFF, sim_page_ops >> 16); }
    if (pgst_n) printf("pgst wr %u rd %u batches %d put %d\n", sim_pgst[1], sim_pgst[16], pgst_n, pgst_put);
    if (fmf) fclose(fmf);
    printf("simulated %ld samples on band %c\n", n, band ? 'B' : 'A');
    printf("vocoder: frames in %u, prepared %u, underruns %u, playback starts %u, silent %u\n",
           voc_stats.frames_in, voc_stats.frames_prepared, voc_stats.underruns, voc_stats.starts, voc_stats.frames_silent);
    return 0;
}
