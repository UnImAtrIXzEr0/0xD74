# Host (macOS/Linux) tests for the DMR receiver and vocoder.
#   make && ./hook_sim in48k.wav usb.wav spk.wav B     (full DSP hook simulation)
#        ./dmr_test in48k.wav out8k.wav [-v]           (receiver + xombe)
#        ./voc_compare frames.bin out.wav              (stepped decode vs xombe, streaming render)
CC     ?= /usr/bin/clang
CFLAGS := -O2 -Wall -Wno-unused-variable -Wno-unused-but-set-variable -Wl,-dead_strip
V      := ../vocoder
VOC    := $(V)/voc.c $(V)/agc.c $(V)/mini_libc.c $(V)/imbe.c $(V)/imbe_tab.c $(V)/imbe_enc.c
# AMBE+2 (receive decoder and D-STAR -> AMBE+2 transcoder) on xombe, as on the radio: one relocatable object
XO     := $(V)/xombe
XO_SRC := $(wildcard $(XO)/src/*/*.c)
xombe_host.o: $(XO_SRC) $(wildcard $(XO)/src/*.h $(XO)/src/*/*.h $(XO)/include/*.h)
	rm -rf xohost && mkdir -p xohost
	for f in $(XO_SRC); do $(CC) -O2 -std=c99 -w -I$(XO)/include -I$(XO)/src -c $$f \
	    -o xohost/$$(echo $$f | sed 's|.*/src/||; s|/|_|').o || exit 1; done
	ld -r -o $@ xohost/*.o
VOC    += xombe_host.o
CFLAGS += -I$(XO)/include
all: hook_sim voc_compare ambe_params dmr_tx_test ysf_tx_test p25_test p25_tx_test imbe_enc_test
C2HOST_SRC = $(addprefix ../codec2/,codec2.c quantise.c lsp.c interp.c phase.c sine.c nlp.c postfilter.c lpc.c kiss_fft.c \
             kiss_fftr.c codec2_fft.c codebookd.c pack.c c2s.c)
c2host.stamp: $(C2HOST_SRC)
	rm -rf c2host && mkdir -p c2host
	for f in $(C2HOST_SRC); do $(CC) -O2 -w -DCODEC2_MODE_EN_DEFAULT=0 -DCODEC2_MODE_3200_EN=1 -I../codec2 \
	    -ffunction-sections -fdata-sections -c $$f -o c2host/$$(basename $$f .c).o || exit 1; done
	touch $@
hook_sim: hook_sim.c ../dsp/hook.c ../dmr_rx.c ../ambe_soft.c ../dmr_tx.c ../ysf_rx.c ../golay24.c ../ysf_tx.c ../nxdn_rx.c ../nxdn_tx.c ../k5.c \
          ../pocsag_rx.c ../pocsag_tx.c ../m17_rx.c ../m17_tx.c ../m17.c ../p25_rx.c ../p25_tx.c ../arm/pos.c $(VOC) c2host.stamp
	$(CC) $(CFLAGS) -DHOST -DPOS_HOST_TEST -I../codec2 -o $@ $(filter %.c %.o,$^) c2host/*.o -lm -Wl,-dead_strip
# DMR channel change: no timing or polarity from the old channel (src/dsp/hook.c): ./chan_test
chan_test: chan_test.c ../dsp/hook.c ../dmr_rx.c ../ambe_soft.c ../dmr_tx.c ../ysf_rx.c ../golay24.c ../ysf_tx.c ../nxdn_rx.c ../nxdn_tx.c ../k5.c \
          ../pocsag_rx.c ../pocsag_tx.c ../m17_rx.c ../m17_tx.c ../m17.c ../p25_rx.c ../p25_tx.c ../arm/pos.c $(VOC) c2host.stamp
	$(CC) $(CFLAGS) -DHOST -DPOS_HOST_TEST -I../codec2 -o $@ $(filter-out ../dsp/hook.c,$(filter %.c %.o,$^)) c2host/*.o -lm -Wl,-dead_strip
# 15.4 s after our own transmission, when the DSP's counter comes round, a received call must go on (src/dsp/hook.c): ./tsc_test
tsc_test: tsc_test.c ../dsp/hook.c ../dmr_rx.c ../ambe_soft.c ../dmr_tx.c ../ysf_rx.c ../golay24.c ../ysf_tx.c ../nxdn_rx.c ../nxdn_tx.c ../k5.c \
          ../pocsag_rx.c ../pocsag_tx.c ../m17_rx.c ../m17_tx.c ../m17.c ../p25_rx.c ../p25_tx.c ../arm/pos.c $(VOC) c2host.stamp
	$(CC) $(CFLAGS) -DHOST -DPOS_HOST_TEST -I../codec2 -o $@ $(filter-out ../dsp/hook.c,$(filter %.c %.o,$^)) c2host/*.o -lm -Wl,-dead_strip
# APRS addressee -> page RIC (src/arm/pager_tx.c): ./pager_addr_test
pager_addr_test: pager_addr_test.c ../arm/pager_tx.c ../arm/m17_pos.h
	$(CC) $(CFLAGS) -o $@ pager_addr_test.c -lm
page_csv.inc: ../arm/ui.c
	sed -n '/^void page_csv(/,/^}/p' $< > $@
# PAGES.CSV lines: length, end, quotes (src/arm/ui.c): ./page_csv_test
page_csv_test: page_csv_test.c page_csv.inc
	$(CC) -O1 -Wall -Wno-unused-function -o $@ $<
mq.inc: ../arm/mmdvm.c
	sed -n '/^#define MQ_N/,/^void mmdvm_tq_req/p' $< > $@
	sed -n '/^void mmdvm_tq_req/,/^}/p' $< | tail -n +2 >> $@
# frames of a long host call, terminal mode (src/arm/mmdvm.c): ./mq_test
mq_test: mq_test.c mq.inc
	$(CC) -O1 -Wall -Wno-unused-function -o $@ $<
# CAT / MMDVM splitter of the ARM firmware (mmdvm_com, cut out of src/arm/mmdvm.c): ./mmdvm_com_test
mmdvm_com.inc: ../arm/mmdvm.c
	sed -n '/^static int cat_char/,/^}/p; /^static int frame_start/,/^}/p; /^static void cat_byte/,/^}/p; /^void mmdvm_com/,/^}/p' $< > $@
mmdvm_com_test: mmdvm_com_test.c mmdvm_com.inc
	$(CC) -O1 -Wall -fsanitize=address,undefined -I. -o $@ $<
# the end of an MMDVM host call without the host's end, menu 997 changed during one (src/arm/mmdvm.c and src/dsp/hook.c, both
# sides of the shared block cut out of the sources, against each other): ./hs_end_test
ARMF := ../arm/mmdvm.c
hs_arm.inc: $(ARMF)
	sed -n '/^#define HS_CALL/p; /^static uint8_t hs_quiet/p; /^static uint8_t hs_nhdr/,/^static uint16_t fifo_end/p; /^static void term_header/,/^}/p; /^static unsigned fifo_used/p; /^static void term_frame/,/^}/p' $< > $@
	sed -n '/^static void hs_service(const volatile uint8_t \*d);/p; /^static void hs_next_go(void);/p; /^#define TERM_QUIET/p; /^uint8_t mmdvm_dsp_stat/p; /^void mmdvm_dsp_req/,/^}/p' $< >> $@
	sed -n '/^void mmdvm_term_update(uint32_t set)$$/,/^}/p; /^enum { HSS_IDLE/,/^static volatile uint8_t hs_keying/p' $< >> $@
	sed -n '/^uint32_t hs_cnt\[8\]/,/aborts, silence ends/p; /^static uint8_t hs_pgwait/,/^static int hs_busy/p; /^static void hs_over/,/^}/p; /^static void hs_abort/,/^}/p' $< >> $@
	sed -n '/^void mmdvm_hs_poll(void)$$/,/^}/p; /^int mmdvm_hs_live/p; /^static void hs_begin/,/^}/p; /^static void hs_next_go(void)$$/,/^}/p; /^static void hs_header(const uint8_t \*h)$$/,/^}/p; /^static void hs_service(const volatile uint8_t \*d)$$/,/^}/p' $< >> $@
hs_dsp.inc: ../dsp/hook.c
	sed -n '/^COLD static void hs_deliver/,/^}/p; /^COLD static int hs_req/,/^}/p; /^COLD static void ht_pull/,/^}/p; /^COLD static void hs_tick(void)$$/,/^}/p' $< > $@
hs_end_test: hs_end_test.c hs_arm.inc hs_dsp.inc
	$(CC) -O1 -w -fsanitize=undefined -I. -o $@ $<
# the same code, every access to what the tasks share a point where another one can cut in: ./hs_race_test
hs_arm_race.inc: hs_arm.inc
	sed 's/__asm__ volatile("" ::: "memory")/pp()/; /^static volatile uint8_t hs_next;/d; s/^static uint8_t hs_hdr\[41\], hs_state, /static uint8_t hs_hdr[41], /' $< > $@
hs_race_test: hs_race_test.c hs_arm_race.inc hs_dsp.inc
	$(CC) -O1 -w -I. -o $@ $<
# DMR polarity proof with a weak signal (src/dmr_rx.c): ./pol_test
pol_test: pol_test.c ../dmr_rx.c ../ambe_soft.c ../golay24.c ../dmr_rx.h
	$(CC) $(CFLAGS) -I.. -o $@ pol_test.c ../ambe_soft.c ../golay24.c -lm

# own position in YSF / M17 calls (src/arm/pos.c): ./pos_test
pos_test: pos_test.c ../arm/pos.c ../arm/pos.h
	$(CC) $(CFLAGS) -o $@ pos_test.c
# DMR packet data, LRRP report (src/arm/dmr_data.c): ./dmr_data_test
dmr_data_test: dmr_data_test.c ../arm/dmr_data.c ../arm/dmr_data.h
	$(CC) $(CFLAGS) -o $@ dmr_data_test.c
# text messages over DMR (src/arm/dmr_sms.c): ./dmr_sms_test
dmr_sms_test: dmr_sms_test.c ../arm/dmr_sms.c ../arm/dmr_sms.h ../arm/dmr_data.c ../arm/dmr_data.h
	$(CC) $(CFLAGS) -o $@ dmr_sms_test.c
# its diagnostic log (SMSLOG=1): ./smslog_test
smslog_test: smslog_test.c ../arm/dmr_sms.c ../arm/dmr_sms.h ../arm/dmr_data.c ../arm/dmr_data.h
	$(CC) $(CFLAGS) -o $@ smslog_test.c
# digital TX trim, menu 996 (src/arm/trim.c): ./trim_test
trim_test: trim_test.c ../arm/trim.c
	$(CC) $(CFLAGS) -o $@ trim_test.c
# the name databases on the SD card (src/arm/sdlook.c, tools/dmrdb.py): make names_check
names_sd_test: names_sd_test.c ../arm/sdlook.c
	$(CC) -O1 -Wall -Wno-unused-function -o $@ $<
names_check: names_sd_test
	rm -rf names_db && mkdir names_db
	printf 'RADIO_ID,CALLSIGN,FIRST_NAME\n1027,N0DMR,A name of 12 and more\n9990000,N1DMR,B\n' > names_db/u.csv
	printf 'RADIO_ID,CALLSIGN,FIRST_NAME\n1027,N0NXDN,Kim\n2,N1NXDN,B\n65535,N9LAST,Z\n65536,NO,NO\n' > names_db/n.csv
	printf '{"1027": "A talkgroup", "91": "World"}' > names_db/t.json
	cd names_db && python3 ../../../tools/dmrdb.py --csv u.csv && python3 ../../../tools/dmrdb.py --nxdn --csv n.csv && python3 ../../../tools/dmrdb.py --tg --json t.json
	./names_sd_test names_db
	rm -rf names_db
# the packed power-on logo: tools/boot_logo.py against src/arm/logo.c
logo_check:
	CC=$(CC) python3 logo_check.py
# DAPNET rubric names on the SD card (src/arm/sdlook.c): ./rubric_sd_test
rubric_sd_test: rubric_sd_test.c ../arm/sdlook.c
	$(CC) $(CFLAGS) -o $@ rubric_sd_test.c
# DAPNET Skyper rubric / time formats (src/arm/dapnet.c): ./dapnet_test
dapnet_test: dapnet_test.c ../arm/dapnet.c
	$(CC) $(CFLAGS) -o $@ $^
# pager hotspot ring + retune state (src/arm/pgst.c): ./pgst_test
pgst_test: pgst_test.c ../arm/pgst.c
	$(CC) $(CFLAGS) -DHOST -o $@ $^
# POCSAG TX round trip through the receiver: ./pocsag_tx_test
pocsag_tx_test: pocsag_tx_test.c ../pocsag_tx.c ../pocsag_rx.c
	$(CC) $(CFLAGS) -o $@ $^ -lm
# pager hotspot ring batches for hook_sim SIM_PGST: ./pgst_gen out.bin ric:text ...; cases: python3 pgst_sim.py
pgst_gen: pgst_gen.c ../pocsag_tx.c ../pocsag_rx.c
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# P25 receiver vs tools/p25_gen.py:  ./p25_test in48k.wav truth.bin [-i]
p25_test: p25_test.c ../p25_rx.c ../dmr_rx.c ../ambe_soft.c ../golay24.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# P25 transmitter: ./p25_tx_test out.wav truth.bin dibits.bin, then ./p25_test out.wav truth.bin and
#   tools/p25_tx_check.py dibits.bin truth.bin
p25_tx_test: p25_tx_test.c ../p25_tx.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# IMBE encoder and decoder: FEC, requantization (an exact round trip), speech levels
imbe_enc_test: imbe_enc_test.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
ambe_params: ambe_params.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# a call too short to be played must not come out at the start of the next: ./voc_rest_test
voc_rest_test: voc_rest_test.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
voc_compare: voc_compare.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# DMR TX encoder/modulator round trip:  ./dmr_tx_test params.bin [bursts.bin [baseband.wav]]
dmr_tx_test: dmr_tx_test.c ../dmr_tx.c ../dmr_rx.c ../ambe_soft.c ../golay24.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# P25 voice through an FM channel with noise:  ./p25_cn_test -cn 6 [-seed n] [-ppm p]
p25_cn_test: p25_cn_test.c fmchan.h ../p25_tx.c ../p25_rx.c ../dmr_rx.c ../ambe_soft.c ../golay24.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $(filter-out %.h,$^) -lm
# DMR voice through an FM channel with noise:  ./dmr_cn_test -cn 6 [-seed n] [-ppm p] [-bs]
dmr_cn_test: dmr_cn_test.c fmchan.h ../dmr_tx.c ../dmr_rx.c ../ambe_soft.c ../golay24.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $(filter-out %.h,$^) -lm
# DMR LC error correction, header and embedded (src/dmr_rx.c): ./dmr_lc_test
dmr_lc_test: dmr_lc_test.c ../dmr_rx.c ../ambe_soft.c ../golay24.c ../dmr_rx.h ../dmr_tx.c
	$(CC) $(CFLAGS) -DHOST -o $@ dmr_lc_test.c ../dmr_tx.c ../ambe_soft.c ../golay24.c -lm
# DMR talker alias (src/dmr_rx.c emb_lc, src/arm/dmr_ta.h): ./dmr_ta_test; a call with one for hook_sim: ./dmr_ta_test wave ...
dmr_ta_test: dmr_ta_test.c ../dmr_rx.c ../ambe_soft.c ../golay24.c ../dmr_rx.h ../dmr_tx.c ../arm/dmr_ta.h
	$(CC) $(CFLAGS) -DHOST -o $@ dmr_ta_test.c ../dmr_tx.c ../ambe_soft.c ../golay24.c -lm
# bursts from dmr_tx_test decoded by MMDVMHost's own classes (needs ref/MMDVMHost clone; json stub only for Log.h)
MMH    := ../../ref/MMDVMHost
mmdvm_check: mmdvm_check.cpp
	mkdir -p stub/nlohmann && echo 'namespace nlohmann { struct json {}; }' > stub/nlohmann/json.hpp
	$(CXX) -std=c++17 -O1 -w -Istub -I$(MMH) -o $@ $< $(addprefix $(MMH)/,DMRSlotType.cpp DMREMB.cpp DMREmbeddedData.cpp \
	    DMRFullLC.cpp DMRCSBK.cpp DMRLC.cpp AMBEFEC.cpp BPTC19696.cpp Golay2087.cpp Golay24128.cpp QR1676.cpp RS129.cpp \
	    CRC.cpp Hamming.cpp Utils.cpp)
# the talker alias as MMDVMHost sends it, read by our receiver:  ./dmr_ta_mmdvm_check | ./dmr_ta_test mmdvm
dmr_ta_mmdvm_check: dmr_ta_mmdvm_check.cpp log_stub.cpp
	mkdir -p stub/nlohmann && echo 'namespace nlohmann { struct json {}; }' > stub/nlohmann/json.hpp
	$(CXX) -std=c++17 -O1 -w -include ctime -Istub -I$(MMH) -o $@ $^ $(addprefix $(MMH)/,DMRTA.cpp DMREmbeddedData.cpp DMRLC.cpp CRC.cpp \
	    Hamming.cpp Utils.cpp)
dmr_test: dmr_test.c ../dmr_rx.c ../ambe_soft.c ../golay24.c xombe_host.o
	$(CC) $(CFLAGS) -o $@ $^ -lm
ambe_file: ambe_file.c xombe_host.o
	$(CC) $(CFLAGS) -o $@ $^ -lm
clean:
	rm -rf hook_sim pgst_gen pgst_test voc_compare dmr_test ambe_file ambe_params dmr_tx_test dmr_lc_test dmr_ta_test dmr_ta_mmdvm_check mmdvm_check stub ysf_tx_test ysf_mmdvm_check \
	    p25_test p25_tx_test imbe_enc_test xe_test mmdvm_com_test mmdvm_com.inc \
	    hs_end_test hs_race_test hs_arm.inc hs_arm_race.inc hs_dsp.inc tsc_test voc_rest_test page_csv_test page_csv.inc mq_test mq.inc
.PHONY: all clean
# direct AMBE+2 encoder (vocoder/xe.c, xombe enc/stepped.c): stepped == xombe_enc_frame_bits, block-paced run:
#   ./xe_test in8k.pcm [out8k.pcm]
xe_test: xe_test.c ../vocoder/xe.c ../vocoder/xc.c xombe_host.o
	$(CC) $(CFLAGS) -DHOST -I$(XO)/src -o $@ $^ -lm
# P25 TX voice, transcoder model vs direct encoder model, both decoded by voc.c:
#   ./p25_voice_cmp in8k.pcm ring.bin out_xc48.raw out_xe48.raw
p25_voice_cmp: p25_voice_cmp.c ../vocoder/xe.c ../vocoder/xc.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -I$(XO)/src -o $@ $^ -lm
# YSF TX encoder/modulator round trip through dmr_rx + ysf_rx:  ./ysf_tx_test [frames.bin [baseband.wav]]
ysf_tx_test: ysf_tx_test.c ../ysf_tx.c ../ysf_rx.c ../golay24.c ../dmr_rx.c ../ambe_soft.c ../dmr_tx.c ../vocoder/imbe_enc.c ../vocoder/imbe.c ../vocoder/imbe_tab.c xombe_host.o
	$(CC) $(CFLAGS) -DHOST -DYSF_TX_VD1 -o $@ $^ -lm
# frames from ysf_tx_test decoded by MMDVMHost's own YSF classes
ysf_mmdvm_check: ysf_mmdvm_check.cpp
	mkdir -p stub/nlohmann && echo 'namespace nlohmann { struct json {}; }' > stub/nlohmann/json.hpp
	$(CXX) -std=c++17 -O1 -w -Istub -I$(MMH) -o $@ $< $(addprefix $(MMH)/,YSFFICH.cpp YSFPayload.cpp YSFConvolution.cpp \
	    Golay24128.cpp CRC.cpp Utils.cpp AMBEFEC.cpp Hamming.cpp Golay2087.cpp)
# NXDN TX encoder/modulator round trip through nxdn_rx:
#   ./nxdn_tx_test [-n noise] [-i] [frames.bin [baseband.wav]]
nxdn_tx_test: nxdn_tx_test.c ../nxdn_tx.c ../nxdn_rx.c ../ambe_soft.c ../golay24.c ../k5.c ../dmr_tx.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# frames from nxdn_tx_test decoded by MMDVMHost's own NXDN classes
nxdn_mmdvm_check: nxdn_mmdvm_check.cpp
	mkdir -p stub/nlohmann && echo 'namespace nlohmann { struct json {}; }' > stub/nlohmann/json.hpp
	$(CXX) -std=c++17 -O1 -w -DUSE_NXDN -Istub -I$(MMH) -o $@ $< $(addprefix $(MMH)/,NXDNLICH.cpp NXDNSACCH.cpp \
	    NXDNFACCH1.cpp NXDNConvolution.cpp NXDNCRC.cpp NXDNLayer3.cpp NXDNAudio.cpp Golay24128.cpp Utils.cpp) log_stub.cpp
# NXDN decode of a 48 kHz FM-discriminator WAV (e.g. HackRF via tools/sdr_fm.py) with per-frame levels / offset
nxdn_file: nxdn_file.c ../nxdn_rx.c ../ambe_soft.c ../golay24.c ../k5.c $(VOC)
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# POCSAG decode of a 48 kHz FM-discriminator WAV (tools/pocsag_gen.py --wav, or HackRF via sdr_fm.py)
pocsag_file: pocsag_file.c ../pocsag_rx.c
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# M17 TX vs the M17 Project's libm17 (ref/libm17 clone, GPL-2.0-or-later)
LM17 := ../../ref/libm17
m17_ref_check: m17_ref_check.c ../m17_tx.c ../m17.c ../k5.c ../golay24.c
	$(CC) $(CFLAGS) -DHOST -I$(LM17) -o $@ $^ $(LM17)/m17.c $(wildcard $(LM17)/payload/*.c $(LM17)/encode/*.c \
	    $(LM17)/math/*.c $(LM17)/phy/*.c $(LM17)/decode/*.c) -lm
# M17 TX encoder/modulator round trip through dmr_rx (+ YSF sharing the front end) + m17_rx:
#   ./m17_tx_test [-n noise] [-i] [-late s] [-meta] [-type hex] [-after hex] [-fade ms] [-ecd 1..3] [-nosync] [-1] [-busy] [-z s] [baseband.wav]
m17_tx_test: m17_tx_test.c ../m17_tx.c ../m17_rx.c ../m17.c ../k5.c ../dmr_rx.c ../ambe_soft.c ../ysf_rx.c ../golay24.c ../vocoder/imbe.c ../vocoder/imbe_tab.c xombe_host.o
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# M17 Packet Mode (texts) and the text in a call's META field, sender to receiver:
#   ./m17_pkt_test [-n noise] [-i] [-m17ch] [-1] [-busy] [-seed n] [-ppm n]
m17_pkt_test: m17_pkt_test.c ../m17_tx.c ../m17_rx.c ../m17.c ../k5.c ../dmr_rx.c ../ambe_soft.c ../golay24.c ../vocoder/imbe.c ../vocoder/imbe_tab.c xombe_host.o
	$(CC) $(CFLAGS) -DHOST -o $@ $^ -lm
# Codec2 3200 (vendored subset src/codec2, LGPL-2.1): reference round trip with host libm
C2SRC := $(addprefix ../codec2/,codec2.c quantise.c lsp.c interp.c phase.c sine.c nlp.c postfilter.c lpc.c kiss_fft.c \
         kiss_fftr.c codec2_fft.c codebookd.c pack.c)
C2DEF := -DCODEC2_MODE_EN_DEFAULT=0 -DCODEC2_MODE_3200_EN=1
c2_ref: c2_ref.c $(C2SRC)
	$(CC) -O2 -w $(C2DEF) -I../codec2 -ffunction-sections -fdata-sections -o $@ $^ -lm -Wl,-dead_strip
# staged Codec2 decoder (src/codec2/c2s.c) vs codec2_decode, + 48 kHz staged output
c2s_test: c2s_test.c ../codec2/c2s.c $(C2SRC)
	$(CC) -O2 -w $(C2DEF) -I../codec2 -ffunction-sections -fdata-sections -o $@ $^ -lm -Wl,-dead_strip
# same, built like the DSP: Codec2 + c2s compiled with the freestanding math shims (vocoder/dsp_sys +
# mini_libc) and the static arena; the test harness itself is a normal host program
C2DSP_SRC := $(C2SRC) ../codec2/c2s.c ../codec2/c2_alloc.c ../vocoder/mini_libc.c
c2s_test_dsp: c2s_test.c $(C2DSP_SRC)
	rm -rf c2dsp && mkdir -p c2dsp
	for f in $(C2DSP_SRC); do $(CC) -O2 -w $(C2DEF) -D__EMBEDDED__ -DC2_ARENA_BYTES=98304 -I../codec2/c2_sys -I../codec2 -I../vocoder \
	    -ffunction-sections -fdata-sections -c $$f -o c2dsp/$$(basename $$f .c).o || exit 1; done
	$(CC) -O2 -w -I../codec2 -o $@ c2s_test.c c2dsp/*.o -Wl,-dead_strip -lm
