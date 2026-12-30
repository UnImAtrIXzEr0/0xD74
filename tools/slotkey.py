#!/usr/bin/env python3
"""Controls the slot rhythm test firmware (make SLOTKEY=1, src/arm/slotkey.c) over USB.

  slotkey.py --port P status          what is learnt, what the last transmission did
  slotkey.py --port P arm VARIANT     the next DMR key-up (one) is switched on and off, 30 ms each, unmodulated
       [--on US] [--off US] [--pre MS] [--stag US] [--max S]
  slotkey.py --port P disarm          the next DMR key-up is an ordinary one (also after every power-off)

The radio transmits only when PTT is pressed. NEVER ON A REPEATER'S CHANNEL, power EL or L. The rhythm is not aligned to any repeater.
Before arming: one ordinary DMR transmission of at least 2 s on the same frequency and power. The firmware takes the power
setting from it, and refuses to transmit without it (deny beep). It is good for 10 minutes. When the time is up the radio
goes back to receive by itself, also while PTT is held.

Variants, what is switched off in the gap: A band switch, B band switch and driver supply, C driver supply only, D as B with
the driver switched on later and off earlier, E nothing (steady carrier for comparison).
"""
import argparse
import os
import struct
import sys

ADDR = 0xC019FF00
FMT = '<I4B3H2BI4B4B8I'                          # struct sk_s, src/arm/slotkey.c
NAMES = ('magic arm variant max_s pre_ms on_us off_us stag_us run end l_hz l_pwr l_d1 l_d2 l_ok l_d0 d_on d_off d_last '
         'n_edge n_defer lat_max late_max n_unlock n_keyed n_slip live_ms').split()
END = ['no transmission since', 'key-down', 'time limit', 'the TX state changed by itself', 'UART blocked',
       'refused: power is not EL or L', 'refused: no value learnt for this frequency and power', 'refused: settings out of range',
       'no RF: unknown entry in the stock table', 'ended by the DSP (its own time limit)', 'refused: no DMR ID set (993)',
       'refused: the learnt value is far above the start value (antenna, battery?)', 'refused: the learnt value is older than 10 minutes']
PWR = ['H', 'M', 'L', 'EL']


def decode(raw):
    d = dict(zip(NAMES, struct.unpack(FMT, raw)))
    if d['magic'] != 0x31594B53:
        sys.exit('this is not the slot rhythm test firmware (991 Version must show V2.15-T1)')
    return d


def settings(variant, on, off, pre, stag, max_s):
    """bytes for ADDR + 5 .. + 0x0D; the same limits as sk_prep"""
    for v, lo, hi, n in ((on, 5000, 60000, 'on'), (off, 5000, 60000, 'off'), (pre, 20, 100, 'pre'),
                         (stag, 100, 2000, 'stag'), (max_s, 1, 8, 'max')):
        if not lo <= v <= hi:
            sys.exit(f'--{n}: {lo} .. {hi}')
    return struct.pack('<3B3H', ord(variant), max_s, pre, on, off, stag)


def show(d):
    print(f"test {'ARMED, variant ' + chr(d['variant']) if d['arm'] else 'not armed'}: on {d['on_us']} us, off {d['off_us']} us, "
          f"first burst {d['pre_ms']} ms after live, at most {d['max_s']} s" + (f", driver {d['stag_us']} us apart" if d['variant'] == 68 else ''))
    if d['l_ok']:
        print(f"learnt: {d['l_hz'] / 1e6:.4f} MHz, power {PWR[d['l_pwr'] & 3]}, DAC {d['l_d1']} / {d['l_d2']} (stock starts at {d['l_d0']})")
    else:
        print('learnt: nothing yet (send an ordinary DMR transmission of 2 s first)')
    print(f"last: {'running' if d['run'] else END[d['end']] if d['end'] < len(END) else d['end']}; {d['n_edge']} commands, "
          f"{d['n_defer']} waits of 50 us, 'D' on {d['d_on']:02X} off {d['d_off']:02X} last {d['d_last']:02X}")
    print(f"longest interrupt delay {d['lat_max'] / 23.2:.1f} us, latest command {d['late_max'] / 23.2:.1f} us behind plan, "
          f"PLL without lock at {d['n_unlock']} commands, {d['n_keyed']} test transmissions since power-on, {d['n_slip']} steps set again, {d['live_ms'] / 1000:.2f} s live")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port')
    ap.add_argument('op', choices=['status', 'arm', 'disarm'])
    ap.add_argument('variant', nargs='?', choices=list('ABCDE'))
    ap.add_argument('--on', type=int, default=30000)
    ap.add_argument('--off', type=int, default=30000)
    ap.add_argument('--pre', type=int, default=40)
    ap.add_argument('--stag', type=int, default=1000)
    ap.add_argument('--max', type=int, default=2)
    a = ap.parse_args()
    if (a.op == 'arm') != bool(a.variant):
        ap.error('arm needs a variant A .. E, the others none')
    new = settings(a.variant, a.on, a.off, a.pre, a.stag, a.max) if a.op == 'arm' else None
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from thd74dbg import cmd, open_port
    s = open_port(a.port)

    def read():
        return decode(b''.join(bytes.fromhex(cmd(s, f'ZR {ADDR + o:08X},{min(16, struct.calcsize(FMT) - o):X}')[3:])
                               for o in range(0, struct.calcsize(FMT), 16)))

    d = read()
    if d['run']:
        sys.exit('it is transmitting: release PTT first')
    if a.op != 'status':
        cmd(s, f'ZW {ADDR + 4:08X},00')
        if new:
            cmd(s, f'ZW {ADDR + 5:08X},{new.hex().upper()}')
            cmd(s, f'ZW {ADDR + 4:08X},01')
        d = read()
    show(d)


if __name__ == '__main__':
    main()
