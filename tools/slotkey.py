#!/usr/bin/env python3
"""Controls the slot rhythm test firmware (make SLOTKEY=1, src/arm/slotkey.c) over USB.

  slotkey.py --port P status          what is learnt, what the last transmission did
  slotkey.py --port P arm VARIANT     the next DMR key-up (one) is switched on and off, 30 ms each
       [--on US] [--off US] [--pre MS] [--stag US] [--max S]
       variant R also: [--up DAC:US,DAC:US,...] [--gap DAC] [--lead US] [--down US] [--tail US] [--split US]
       (a DAC value is 0 .. 255, or with a % sign part of the learnt one)
       or instead of these a free table: --steps BITS:DAC:US,BITS:DAC:US,... [--rf N]
       and with it: [--track [--hold N]] [--mod [--sym US] [--lat US]] [--relock US [--fast US] [--alt] [--nolock]]
  slotkey.py --port P curve HZ,HZ,... [--shift US] [--space US]
                                      a frequency curve against the jump after every switch-on: up to 56 points in Hz, 250 us
                                      apart or as given (missing ones 0), from the moment the ARM sends "on" + shift (negative = earlier).
                                      It stays until power-off; the sign and the shift are to be found by measuring
  slotkey.py --port P curve off | default (default: the built-in one, also after every power-on)
  slotkey.py --port P hpc MS|off|default
                                      time constant the high-pass compensation counts with, all our digital modes, until power-off
  slotkey.py --port P disarm          the next DMR key-up is an ordinary one (also after every power-off)

The radio transmits only when PTT is pressed. NEVER ON A REPEATER'S CHANNEL, power EL or L. The rhythm is not aligned to any repeater.
Before arming: one ordinary DMR transmission of at least 2 s on the same frequency and power. The firmware takes the power
setting from it, and refuses to transmit without it (deny beep). It is good for 10 minutes. When the time is up the radio
goes back to receive by itself, also while PTT is held.

Variants, what is switched off in the gap: A band switch, B band switch and driver supply, C driver supply only, D as B with
the driver switched on later and off earlier, E nothing (steady carrier for comparison).
R soft edges, all of it to be tuned by measuring. In the gap the power voltage waits at --gap. Band switch and driver go on;
--lead later RF begins to rise: the DAC takes the values of --up one after the other, each for its time (above the learnt value at
most 2 ms in all), then the learnt value. At the end the DAC goes to 0 for --down (rounds the edge a little, 0 = not), then soft
off, and --tail later band switch and driver off. --split: the band switch goes on after and off before the driver by this much
(negative: the driver on after and off before the band switch). --on counts from the start of the rise to the soft off, --on plus
--off is the period. Begin with short times in --up and lengthen them: too long means too much power at first.
--steps: 2 to 16 steps in order. BITS is any of b (band switch on), d (driver on), s (soft off), or - for none. DAC may be left out:
it stays as it is. US 100 .. 60000, * once for the rest of the period (--on plus --off), or auto once
in a step above the learnt value: the time the power voltage needs from the gap's value to the learnt one, --tau x ln((DAC - gap) /
(DAC - learnt)), so that the edge stays right when the learnt value moves (3160 us fits power EL from 0, 3000 L from 20 %). --rf N: RF begins to rise at step N, counted
from 0 (the curve and the phase count from there); without it the first step with band switch, driver and a DAC value.
The last step is the gap: band switch and driver off, with a DAC value not above the learnt one.
--track: the learnt value follows the power. Needs a step with DAC t instead of 100% (the flat part, 5 ms or more), and to correct
the time of the edge too, auto in the step before it. The radio measures the current of the final stage in the flat part, holds it against
the stock's thresholds and corrects in the gap. status shows what it read, by ms after the start of RF.
--hold N (1 .. 60): not the stock's thresholds, which are wide, but its target +- N/16 of a step of its scale.
--mod: the DSP sends a real DMR call, a burst every 60 ms, and the gap is made to fit it. --sym: from the start of RF (step --rf) to the
beginning of the first symbol; the 132 symbols take 27500 us, the flat part has to last until then. --lat: how much later than computed the
symbols are on the air; to be found by measuring (too small: the symbols come late in the burst). Period 60 ms only.
--align [US]: with --mod, the call goes out in time with the repeater heard last on this channel: same timeslot, same time (TS1 with TC 0,
TS2 with TC 1). It takes the downlink's bursts of the last moment before PTT; none within 2 s before PTT, fewer than 3 or unsteady ones: no RF.
US is the time from the antenna to the DSP on receive, on top of --lat. 1903 puts our bursts at the same time as the
downlink's; the default 1765 puts them 0.13 ms after it, where bought radios are. If they come X us later than wanted, add X.
status shows what it went by. ONLY ON YOUR OWN HOTSPOT, and only with its downlink already running.
--relock US (measured with V2.15-T10: makes the jump worse, and --fast lasts about twice as long as given): the frequency is sent once more this long before RF begins, in every period. This starts the PLL's fast mode, which then
catches the jump of the switch-on, whatever the antenna does; the built-in curve stays out (one loaded with curve does not). --fast US: how long the fast
mode lasts (without it the stock's 5000), counted from when the sub-MPU has passed the command on. It has to last over the edge and
end before the first symbol, --sym after RF begins. --alt: in turn 2 Hz higher, if the same value does not start it. --nolock: go on although the
PLL does not report lock at the switch-on (without it the test ends, no RF).
Example: --track --rf 2 --steps d:0:300,bd:0:300,bd:255:auto,bd:t:27980,bd:0:300,bds::1500,-:0:*
Example: --steps d:20%:300,bd::200,bd:255:1200,bd:130%:300,bd:100%:27000,bds:0:1500,-:20%:*
"""
import argparse
import math
import os
import struct
import sys

ADDR = 0xC019FF00
FMT = '<I4B3H2BI4B4B8I4B64s2Hh2B4B3H3HhH60s2I2i2BH2BH2H2I'                        # struct sk_s, src/arm/slotkey.c
NAMES = ('magic arm variant max_s pre_ms on_us off_us stag_us run end l_hz l_pwr l_d1 l_d2 l_ok l_d0 d_on d_off d_last '
         'n_edge n_defer lat_max late_max n_unlock n_keyed n_slip live_ms n_step rf_step opt relock steps '
         'tau_us sym_us lat_us l_max spare2 th3 th2 th1 th0 dac dac_lo dac_hi n_read n_adj n_skip adj_us mean rd n_sync n_wait err err_max hold tgt n_spi l_rd spare3 n_bad fast n_norep n_relock n_nolock').split()
END = ['no transmission since', 'key-down', 'time limit', 'the TX state changed by itself', 'UART blocked',
       'refused: power is not EL or L', 'refused: no value learnt for this frequency and power', 'refused: settings out of range',
       'no RF: unknown entry in the stock table', 'ended by the DSP (its own time limit)', 'refused: no DMR ID set (993)',
       'refused: the learnt value is far above the start value (antenna, battery?)', 'refused: the learnt value is older than 10 minutes',
       'ended: the power DAC could not be set back in time (SPI blocked)',
       'refused: the steps of variant R break a rule', 'refused: --track, --mod or --align with values out of range',
       'ended: the PLL did not report lock before a switch-on',
       'refused before the test began, still armed: timeslot busy, other color code, terminal mode, hotspot call or data job']
PWR = ['H', 'M', 'L', 'EL']


def decode(raw):
    d = dict(zip(NAMES, struct.unpack(FMT, raw)))
    if d['magic'] != 0x31594B53:
        sys.exit('this is not the slot rhythm test firmware (991 Version must show V2.15-T16)')
    return d


CURVE = 0x80001C00                               # src/dsp/hook.c sk_out
CURVE_MAGIC, CURVE_OFF, CURVE_N = 0x31434B53, 0x46464F53, 56


def curve(text, shift, space=250):
    """(shift in us, points, their spacing in us) -> bytes for CURVE + 8, CURVE + 0x40 and CURVE + 0x10"""
    try:
        v = [int(round(float(x))) for x in text.split(',')]
    except ValueError:
        sys.exit('curve: numbers in Hz, separated by commas, or off')
    if len(v) > CURVE_N or any(abs(x) > 1500 for x in v):
        sys.exit(f'curve: at most {CURVE_N} points, -1500 .. 1500 Hz')
    if not -20000 <= shift <= 20000:
        sys.exit('--shift: -20000 .. 20000')
    if not 100 <= space <= 1000:
        sys.exit('--space: 100 .. 1000')
    return struct.pack('<i', shift), struct.pack(f'<{CURVE_N}h', *(v + [0] * (CURVE_N - len(v)))), struct.pack('<I', space)


PHASE = ['before the call', 'wake-up', 'header', 'voice', 'terminator', 'last burst or after it', 'data']


def show_late(raw):                                                 # hook.c sk_note
    w = struct.unpack('<32I', raw)
    if w[0] != 0x31474C53:
        return
    n = w[1] & 0xFF
    print(f"DSP calls late by a block or more: {n} times in the last key-up, {w[1] >> 8 & 0xFF} blocks left out of pauses again")
    for i in range(max(0, n - 5), n):
        e = w[2 + 6 * (i % 5):8 + 6 * (i % 5)]
        print(f"  {(e[0] & 0xFFFF) / 2:7.1f} ms after PTT: {e[0] >> 16} us late, {e[1] & 15 or 'no'} blocks lost, {PHASE[min(e[1] >> 4 & 15, 6)]}"
              f"{', pause' if e[1] >> 8 & 1 else ''}, symbol {e[1] >> 12}; blocks before it, latest first (ms: our TX part, our RX part, in all): "
              + ', '.join(f'{(x & 0xFFF) * 128 / 278400:.2f} {(x >> 12 & 0xFFF) * 128 / 278400:.2f} {(x >> 24) / 32:.2f}' for x in e[2:]))


def show_curve(raw):
    magic, _, shift, _, space = struct.unpack_from('<IIiII', raw)
    n, late = struct.unpack_from('<II', raw, 0xC0)
    lost, slip = n >> 20 & 63, n >> 26
    n &= 0xFFFFF
    if lost:
        print(f"DSP: {lost} blocks of 0.5 ms lost in the last key-up" + (f", {slip} of them in the call itself: late by that much until the next pause or the one after it, then made up for" if slip else ', all before the call began: no harm'))
    if magic != CURVE_MAGIC:
        print('curve: off' if magic == CURVE_OFF else f'curve: the built-in one; last time {n} samples corrected, DSP called at most {late / 92.8:.0f} us late')
        return
    print(f"curve: shift {shift} us, every {space} us, {','.join(str(x) for x in struct.unpack_from(f'<{CURVE_N}h', raw, 0x40))} Hz; "
          f"last time {n} samples corrected, DSP called at most {late / 92.8:.0f} us late")


BAND, DRV, SOFT, DAC, TRACK, AUTO, MAXST = 1, 2, 4, 8, 16, 32, 16
HPC, HPC_MAGIC = CURVE + 0x18, 0x48500000
ALIGN, ALIGN_MAGIC, ALIGN_US = CURVE + 0x14, 0x414C0000, 1765      # hook.c sk_align


def dac(text, learnt):
    t = text.strip()
    try:
        v = round(float(t[:-1]) * learnt / 100) if t.endswith('%') else int(t)
    except ValueError:
        v = -1
    if not 0 <= v <= 255:
        sys.exit(f'DAC value {text}: 0 .. 255, or a percentage of the learnt value')
    return v


def soft(learnt, up, gap, lead, down, tail, split, on, off):
    """variant R as (number of steps, the one at which RF begins, [(bits, DAC, us), ...]); the same rules as steps_ok"""
    rest = dac(gap, learnt)
    ramp = []
    for x in up.split(','):
        d, _, us = x.partition(':')
        if not us.strip().isdigit():
            sys.exit('--up: DAC:US,DAC:US,...')
        ramp.append((dac(d, learnt), int(us)))
    allon, first = BAND | DRV, DRV if split > 0 else BAND
    sp = abs(split)
    st = [(first, 0, sp)] if sp else []
    st.append((allon, 0, lead - sp))
    rf = len(st)
    st += [(allon | DAC, d, us) for d, us in ramp]
    st.append((allon | DAC, learnt, on - sum(us for _, us in ramp) - down))
    if down:
        st.append((allon | DAC, 0, down))
    st.append((allon | SOFT | (0 if down else DAC), 0, tail - sp))
    if sp:
        st.append((first | SOFT, 0, sp))
    st.append((DAC, rest, off - lead - tail))
    if len(st) > MAXST:
        sys.exit(f'{len(st)} steps, at most {MAXST}: fewer values in --up')
    if any(not 100 <= us <= 60000 for _, _, us in st):
        sys.exit('every step needs 100 .. 60000 us: ' + ', '.join(str(us) for _, _, us in st))
    if sum(us for d, us in ramp if d > learnt) > 2000:
        sys.exit('--up: above the learnt value for more than 2 ms')
    if rest > learnt:
        sys.exit('--gap is above the learnt value')
    if lead > 20000:
        sys.exit('--lead: at most 20000')
    if not 10000 <= on + off <= 120000:
        sys.exit('--on plus --off: 10000 .. 120000')
    return len(st), rf, st


def free(learnt, text, rf, period, tau=3160):
    """--steps as (number of steps, the one at which RF begins, [(bits, DAC, us), ...]); the same rules as steps_ok"""
    st, star, auto = [], None, None
    for i, x in enumerate(text.split(',')):
        p = x.strip().split(':')
        if len(p) != 3 or not p[0] or p[0] != '-' and (set(p[0]) - set('bds') or len(set(p[0])) != len(p[0])):
            sys.exit(f'--steps: {x}: BITS:DAC:US, BITS of b, d, s or -')
        bits = sum({'b': BAND, 'd': DRV, 's': SOFT}[c] for c in p[0] if c != '-')
        trk = p[1].strip() == 't'
        if trk and (set(p[0]) != {'b', 'd'}):
            sys.exit('DAC t: only with band switch and driver on, without soft off')
        v = learnt if trk else dac(p[1], learnt) if p[1].strip() else 0
        if p[1].strip():
            bits |= DAC | (TRACK if trk else 0)
        if p[2].strip() == '*' and star is None:
            star = i
        elif p[2].strip() == 'auto' and auto is None:
            auto = i
        elif not p[2].strip().isdigit():
            sys.exit(f'--steps: {x}: US is a number, * once or auto once')
        st.append([bits, v, 0 if i in (star, auto) else int(p[2])])
    if auto is not None:
        top, gap = st[auto][1], st[-1][1]
        if not st[auto][0] & DAC or not gap <= learnt < top:
            sys.exit('auto: only in a step with a DAC value above the learnt one, and a gap not above it')
        st[auto][2] = round(tau * math.log((top - gap) / (top - learnt)))
        if auto + 1 < len(st) and st[auto + 1][0] & TRACK:
            st[auto][0] |= AUTO
    if star is not None:
        st[star][2] = period - sum(x[2] for x in st)
    if not 2 <= len(st) <= MAXST:
        sys.exit(f'--steps: {len(st)} steps, 2 .. {MAXST} are possible')
    if any(not 100 <= x[2] <= 60000 for x in st):
        sys.exit('every step needs 100 .. 60000 us: ' + ', '.join(str(x[2]) for x in st))
    last = st[-1]
    if last[0] & (BAND | DRV) or not last[0] & DAC or last[1] > learnt:
        sys.exit('the last step must have band switch and driver off and a DAC value not above the learnt one')
    if any(st[i][0] & AUTO and st[i + 1][2] < 5000 for i in range(len(st) - 1)):
        sys.exit('the step with DAC t after auto: at least 5000 us')
    now = up = 0
    for bits, v, us in st:
        now = v if bits & DAC else now
        up += us if now > learnt else 0
    if up > 2000:
        sys.exit(f'above the learnt value for {up} us, at most 2000')
    if sum(x[2] for x in st) != period or not 10000 <= period <= 120000:
        sys.exit(f"the steps are {sum(x[2] for x in st)} us long, --on plus --off {period} (10000 .. 120000)")
    if rf is None:
        rf = next((i for i, x in enumerate(st) if x[0] & (BAND | DRV | DAC) == BAND | DRV | DAC), None)
    if rf is None or not 0 <= rf < len(st) or sum(x[2] for x in st[:rf]) > 20000:
        sys.exit('--rf: a step number, at most 20000 us after the start')
    return len(st), rf, [tuple(x) for x in st]


def with_relock(learnt, a):
    """free(), and with --relock a first step: as the gap, its length so that it begins that long before RF"""
    if a.relock is None:
        return free(learnt, a.steps, a.rf, a.on + a.off, a.tau)
    n, rf, st = free(learnt, a.steps, a.rf, a.on + a.off - 1000, a.tau)
    us = a.relock - sum(x[2] for x in st[:rf])
    left = st[-1][2] + 1000 - us
    if n == MAXST or us < 1000 or left < 1500:
        sys.exit('--relock: at least 1000 us before the first step, one step less in --steps, and the gap has to stay longer than it')
    return n + 1, rf + 1, [(0, 0, us)] + st[:-1] + [(st[-1][0], st[-1][1], left)]


def pack_steps(n, rf, st, opt=0, relock=0):
    """bytes for ADDR + 0x3C"""
    return struct.pack('<4B', n, rf, opt, relock) + b''.join(struct.pack('<2BH', *x) for x in st).ljust(4 * MAXST, b'\0')


def show_steps(d):
    for i in range(min(d['n_step'], MAXST)):
        bits, v, us = struct.unpack_from('<2BH', d['steps'], 4 * i)
        print(f"  {'RF ' if i == d['rf_step'] else '   '}{us:6d} us  band {'on ' if bits & BAND else 'off'}  driver {'on ' if bits & DRV else 'off'}"
              f"{'  soft off' if bits & SOFT else ''}{f'  DAC {v}' if bits & DAC else ''}{', follows the power' if bits & TRACK else ''}{', time follows it' if bits & AUTO else ''}")


def settings(variant, on, off, pre, stag, max_s):
    """bytes for ADDR + 5 .. + 0x0D; the same limits as sk_prep"""
    for v, lo, hi, n in ((on, 5000, 60000, 'on'), (off, 5000, 60000, 'off'), (pre, 20, 90, 'pre'),
                         (stag, 100, 2000, 'stag'), (max_s, 1, 8, 'max')):
        if not lo <= v <= hi:
            sys.exit(f'--{n}: {lo} .. {hi}')
    return struct.pack('<3B3H', ord(variant), max_s, pre, on, off, stag)


def show(d):
    print(f"test {'ARMED, variant ' + chr(d['variant']) if d['arm'] else 'not armed'}: on {d['on_us']} us, off {d['off_us']} us, "
          f"first burst {d['pre_ms']} ms after live, at most {d['max_s']} s" + (f", driver {d['stag_us']} us apart" if d['variant'] == 68 else ''))
    if d['variant'] == 82:
        show_steps(d)
    if d['relock'] & 16:
        print(f"frequency sent again in step {d['relock'] & 15}{', in turn 2 Hz higher' if d['relock'] & 32 else ''}{', switch-ons without lock only counted' if d['relock'] & 64 else ''}; "
              f"fast mode {('%.2f ms' % (d['fast'] / 480)) if d['fast'] else 'as the stock has it'}. Last time: sent {d['n_relock']} times, "
              f"{d['n_nolock']} switch-ons without lock, {d['n_norep']} before the sub-MPU had answered")
    if d['l_ok']:
        print(f"learnt: {d['l_hz'] / 1e6:.4f} MHz, power {PWR[d['l_pwr'] & 3]}, DAC {d['l_d1']} / {d['l_d2']} (stock starts at {d['l_d0']})")
    else:
        print('learnt: nothing yet (send an ordinary DMR transmission of 2 s first)')
    print(f"last: {'running' if d['run'] else END[d['end']] if d['end'] < len(END) else d['end']}; {d['n_edge']} commands, "
          f"{d['n_defer']} waits of 50 us, 'D' on {d['d_on']:02X} off {d['d_off']:02X} last {d['d_last']:02X}")
    print(f"longest interrupt delay {d['lat_max'] / 92.8:.1f} us, latest command {d['late_max'] / 92.8:.1f} us behind plan, "
          f"PLL without lock at {d['n_unlock']} commands, {d['n_keyed']} test transmissions since power-on, {d['n_slip']} steps set again, {d['live_ms'] / 1000:.2f} s live")


def show_track(d):
    print(f"power: target {d['tgt']}{' +- %d/16' % d['hold'] if d['hold'] else ''}, read when learnt {d['l_rd']}, thresholds {d['th3']} {d['th2']} {d['th1']} {d['th0']}, last mean {d['mean'] / 16:.1f} from {d['n_read']} readings in all; "
          f"{d['n_adj']} corrections, DAC now {d['dac'] >> 8}/{d['dac'] & 255}, lowest {d['dac_lo'] >> 8}/{d['dac_lo'] & 255}, highest {d['dac_hi'] >> 8}/{d['dac_hi'] & 255}, "
          f"time above the value {d['adj_us']:+d} us, {d['n_skip']} scans left out")
    print('  read at ms after RF start: ' + ' '.join(f'{i}:{v}' for i, v in enumerate(d['rd']) if v))
    if d['opt'] & 2:
        print(f"bursts: {d['n_sync']} gaps set to the DSP's time, last by {d['err'] / 92.8:+.1f} us, at most {d['err_max'] / 92.8:.1f} us, "
              f"{d['n_wait']} ms without a burst announced; first symbol {d['sym_us']} us after RF start, --lat {d['lat_us']}")


def show_align(raw):
    n, spread, age, wait, us = struct.unpack('<4Ii', raw[:20])
    clk = struct.unpack('<I', raw[20:])[0]
    why = {1: 'in time', 2: 'no RF: no downlink heard on this channel', 3: 'no RF: the last downlink burst is too old', 4: 'no RF: fewer than 3 downlink bursts',
           5: 'no RF: the downlink bursts disagree', 6: 'no RF: the transmitter did not come up within 1 s'}.get(n & 255)
    if why:
        print(f"last --align: {why}; {n >> 8} downlink bursts, {spread} us apart at most, the last {age} ms before PTT, waited {wait / 48:.2f} ms, delays {us} us, DSP clock {(clk / 16704000 - 1) * 1e6 if clk else 0:+.1f} ppm")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port')
    ap.add_argument('op', choices=['status', 'arm', 'disarm', 'curve', 'hpc'])
    ap.add_argument('variant', nargs='?', help='A .. E, R, or the curve, or ms')
    ap.add_argument('--on', type=int, default=30000)
    ap.add_argument('--off', type=int, default=30000)
    ap.add_argument('--pre', type=int, default=40)
    ap.add_argument('--stag', type=int, default=1000)
    ap.add_argument('--max', type=int, default=2)
    ap.add_argument('--up', default='255:600,160:300,130%:300')
    ap.add_argument('--gap', default='45%')
    ap.add_argument('--lead', type=int, default=1000)
    ap.add_argument('--down', type=int, default=300)
    ap.add_argument('--tail', type=int, default=1500)
    ap.add_argument('--split', type=int, default=0)
    ap.add_argument('--steps')
    ap.add_argument('--rf', type=int)
    ap.add_argument('--tau', type=int, default=3160)
    ap.add_argument('--track', action='store_true')
    ap.add_argument('--hold', type=int, default=0)
    ap.add_argument('--mod', action='store_true')
    ap.add_argument('--sym', type=int, default=1950)
    ap.add_argument('--lat', type=int, default=0)
    ap.add_argument('--align', type=int, nargs='?', const=ALIGN_US)
    ap.add_argument('--relock', type=int)
    ap.add_argument('--fast', type=int)
    ap.add_argument('--alt', action='store_true')
    ap.add_argument('--nolock', action='store_true')
    ap.add_argument('--space', type=int, default=250)
    ap.add_argument('--shift', type=int, default=0)
    argv = sys.argv[1:]
    for i, x in enumerate(argv):                 # a curve may begin with a minus sign: not an option
        if x == 'curve' and i + 1 < len(argv) and argv[i + 1][:1] == '-' and argv[i + 1][1:2].isdigit():
            argv[i + 1] = ' ' + argv[i + 1]
    a = ap.parse_args(argv)
    if (a.op in ('arm', 'curve', 'hpc')) != bool(a.variant) or a.op == 'arm' and a.variant not in list('ABCDER'):
        ap.error('arm needs a variant A .. E or R, curve its points or off, hpc ms, off or default, the others nothing')
    if (a.steps or a.rf is not None) and not (a.op == 'arm' and a.variant == 'R' and a.steps):
        ap.error('--steps and --rf belong to arm R')
    if (a.track or a.mod) and not a.steps:
        ap.error('--track and --mod need --steps')
    if a.mod and (a.on + a.off != 60000 or not 0 <= a.sym <= 5000 or not -10000 <= a.lat <= 10000):
        ap.error('--mod: period 60000, --sym 0 .. 5000, --lat -10000 .. 10000')
    if a.align is not None and (not a.mod or not -5000 <= a.align <= 20000):
        ap.error('--align: -5000 .. 20000 us, with --mod')
    if a.relock is not None and (not a.steps or not 1000 <= a.relock <= 18000):
        ap.error('--relock: 1000 .. 18000 us, with --steps')
    if (a.fast is not None or a.alt or a.nolock) and a.relock is None or a.fast is not None and not 500 <= a.fast <= 17000:
        ap.error('--fast: 500 .. 17000 us; --fast, --alt and --nolock need --relock')
    if a.hold and (not a.track or not 1 <= a.hold <= 60):
        ap.error('--hold: 1 .. 60, with --track')
    if a.track and not 500 <= a.tau <= 6000:
        ap.error('--track: --tau 500 .. 6000')
    if a.op == 'hpc' and a.variant not in ('off', 'default') and not (a.variant.isdigit() and 5 <= int(a.variant) <= 500):
        ap.error('hpc: 5 .. 500 ms, off or default')
    cur = curve(a.variant, a.shift, a.space) if a.op == 'curve' and a.variant not in ('off', 'default') else None
    new = settings(a.variant, a.on, a.off, a.pre, a.stag, a.max) if a.op == 'arm' else None
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from thd74dbg import cmd, open_port
    s = open_port(a.port)

    def mem(addr, size):
        return b''.join(bytes.fromhex(cmd(s, f'ZR {addr + o:08X},{min(16, size - o):X}')[3:]) for o in range(0, size, 16))

    def read():
        return decode(mem(ADDR, struct.calcsize(FMT)))

    d = read()
    if d['run']:
        sys.exit('it is transmitting: release PTT first')
    ramp = None
    if a.op == 'arm' and a.variant == 'R':
        if not d['l_ok']:
            sys.exit('nothing learnt yet: one ordinary DMR transmission of at least 2 s first')
        ramp = (pack_steps(*with_relock(d['l_d1'], a), a.track + 2 * a.mod + 4 * (a.align is not None), 0 if a.relock is None else 16 + 32 * a.alt + 64 * a.nolock) if a.steps else
                pack_steps(*soft(d['l_d1'], a.up, a.gap, a.lead, a.down, a.tail, a.split, a.on, a.off)))
        if a.track and not any(ramp[4 + 4 * i] & TRACK for i in range(ramp[0])):
            sys.exit('--track: no step with DAC t')
    if a.op == 'hpc':
        v = {'off': HPC_MAGIC + 1, 'default': 0}.get(a.variant)
        cmd(s, f"ZW {HPC:08X},{struct.pack('<I', HPC_MAGIC + int(a.variant) if v is None else v).hex().upper()}")
    elif a.op == 'curve':
        if a.variant != 'default':
            cmd(s, f"ZW {CURVE:08X},{struct.pack('<I', CURVE_OFF).hex().upper()}")
        else:
            cmd(s, f'ZW {CURVE:08X},00000000')
        if cur:
            cmd(s, f'ZW {CURVE + 8:08X},{cur[0].hex().upper()}')
            for o in range(0, len(cur[1]), 16):
                cmd(s, f'ZW {CURVE + 0x40 + o:08X},{cur[1][o:o + 16].hex().upper()}')
            cmd(s, f'ZW {CURVE + 0x10:08X},{cur[2].hex().upper()}')
            back = mem(CURVE, 0xB0)
            if back[8:12] != cur[0] or back[0x40:0xB0] != cur[1] or back[0x10:0x14] != cur[2]:
                sys.exit('the curve did not arrive as sent: it stays off')
            cmd(s, f"ZW {CURVE:08X},{struct.pack('<I', CURVE_MAGIC).hex().upper()}")
    elif a.op != 'status':
        cmd(s, f'ZW {ADDR + 4:08X},00')
        if new:
            cmd(s, f'ZW {ADDR + 5:08X},{new.hex().upper()}')
            if ramp:
                for o in range(0, len(ramp), 16):
                    cmd(s, f'ZW {ADDR + 0x3C + o:08X},{ramp[o:o + 16].hex().upper()}')
                if mem(ADDR + 0x3C, len(ramp)) != ramp:
                    sys.exit('the steps did not arrive as sent: not armed')
                cmd(s, f"ZW {ADDR + 0x80:08X},{struct.pack('<2Hh', a.tau, a.sym, a.lat).hex().upper()}")
                cmd(s, f'ZW {ADDR + 0xE8:08X},{a.hold:02X}')
                cmd(s, f"ZW {ADDR + 0xF0:08X},{struct.pack('<H', round((a.fast or 0) * 0.48)).hex().upper()}")
                if a.align is not None:
                    v = struct.pack('<I', ALIGN_MAGIC | (a.lat + a.align & 0xFFFF))
                    cmd(s, f'ZW {ALIGN:08X},{v.hex().upper()}')
                    if mem(ALIGN, 4) != v:
                        sys.exit('the delay did not arrive as sent: not armed')
            cmd(s, f'ZW {ADDR + 4:08X},01')
        d = read()
    show(d)
    if d['variant'] == 82 and d['n_keyed']:
        show_track(d)
    f = mem(0x01C41010, 4)[0] & 0x50             # SPIFLG: overrun, bit error
    print(f"SPI: {'ERROR FLAG SET, the converter is not read (current, battery): switch the radio off and on' if f else 'no error flag'}; "
          f"since power-on {d['n_spi']} cleared, {d['n_bad']} scans of the converter bad")
    h = struct.unpack('<I', mem(HPC, 4))[0] ^ HPC_MAGIC
    print('high-pass compensation: ' + ('off' if h == 1 else f'{h} ms' if 5 <= h <= 500 else 'as built'))
    n, late, miss, lead, jump = struct.unpack('<5I', mem(CURVE + 0xD0, 20))
    if n < 1 << 24:                              # every digital key-up, the last one
        print(f"modulator hand-over, last digital key-up: {n} blocks, {late} packed too late by the stock (a phase jump each up to V2.15-T6), "
              f"{jump} of them after the modulator had read old samples, {miss} too late in spite of the early copy, least lead {lead} samples of 24")
    show_align(mem(CURVE + 0xE4, 24))
    show_late(mem(0x80001B80, 128))
    show_curve(mem(CURVE, 0xC8))


if __name__ == '__main__':
    main()
