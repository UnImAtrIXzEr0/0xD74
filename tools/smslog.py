#!/usr/bin/env python3
"""Why was the answer to one of our DMR texts missed? Log of a SMSLOG=1 build (both images), over USB. Read-only.

  smslog.py --elf build/X/callerid.elf [--port P] [-o out.txt]      (the elf of the ARM image on the radio)

Each line: time (s, the DSP's clock), step, then what the DSP received on each band since the line before. Kept in RAM: lost when the radio
is switched off. It holds no IDs and no text. Reading the result, for a text that timed out:
  no data syncs           nothing received: hotspot not sending, transmitter off too late, or the receiver was paused
  syncs, slot type bad    signal there, but too many bit errors, or the wrong polarity
  colour code drops       channel's colour code against the hotspot's
  header, checksum bad    header received with bit errors
  lost / waiting          the mailbox to the ARM was full
"""
import argparse
import struct
import subprocess
import sys

import thd74dbg

MAGIC = 0x4C534D53
EV = {1: 'sent', 2: 'off the air', 3: 'HEADER, CHECKSUM BAD', 4: 'header for others', 5: 'answer', 6: 'ANSWER NOT OURS', 7: 'NO ANSWER IN TIME',
      8: 'finished', 9: 'waiting', 10: 'HELD BACK, channel busy'}
CNT = ('data sync', 'voice sync', 'cach', 'SLOT TYPE BAD', 'csbk', 'header/block', 'other', 'COLOUR CODE')


def symbol(elf, name):
    for nm in ('arm-none-eabi-nm', 'llvm-nm', 'nm'):
        try:
            out = subprocess.run([nm, elf], capture_output=True, text=True).stdout
        except FileNotFoundError:
            continue
        for line in out.splitlines():
            f = line.split()
            if len(f) == 3 and f[2] == name:
                return int(f[0], 16)
    sys.exit(f'{name} not in {elf} (SMSLOG=1 build? arm-none-eabi-nm on the PATH?)')


def entry(raw, prev):
    t, ev, *dsp = struct.unpack('<14I', raw)
    s = f'{t / 1000:10.2f}  {EV.get(ev >> 24, ev >> 24):<22} {ev & 0xFFFFFF:06x}'
    if dsp[8] != 0x474F4C53:
        return s + '  (no counters: DSP image without SMSLOG=1?)', None
    h = struct.unpack('<16H', raw[8:40])
    for b in range(2):
        st = dsp[9] >> (16 * b) & 0xFFFF
        d = [(h[8 * b + k] - (prev[8 * b + k] if prev else h[8 * b + k])) & 0xFFFF for k in range(8)]
        s += (f' | {"AB"[b]} {"on" if st & 1 else "PAUSED"} pol {"ok" if st >> 4 & 1 else "?"} cc {(st >> 8 & 15) - 1}/{(st >> 12 & 15) - 1} '
              + ', '.join(f'{n} {v}' for n, v in zip(CNT, d) if v))
    if dsp[10]:
        s += f' | lost {dsp[10] >> 16}, waiting {dsp[10] & 0xFFFF}'
    return s, h


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--port')
    ap.add_argument('-o')
    a = ap.parse_args()
    addr = symbol(a.elf, 'sms_log')
    s = thd74dbg.open_port(a.port)

    def read(ad, n):
        return b''.join(bytes.fromhex(thd74dbg.cmd(s, f'ZR {ad + o:08X},{min(56, n - o):X}')[3:]) for o in range(0, n, 56))
    magic, n = struct.unpack('<2I', read(addr, 8))
    if magic != MAGIC:
        sys.exit('no log there: another ARM image than this elf?')
    lines, prev = [f'{n} steps'], None
    for k in range(max(0, n - 64), n):
        line, prev = entry(read(addr + 8 + 56 * (k & 63), 56), prev)
        lines.append(line)
    out = '\n'.join(lines)
    print(out)
    if a.o:
        open(a.o, 'w').write(out + '\n')


if __name__ == '__main__':
    main()
