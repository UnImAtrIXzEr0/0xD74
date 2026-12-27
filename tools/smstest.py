#!/usr/bin/env python3
"""A series of DMR texts from the radio, to catch a missed answer. SMSLOG=1 build (both images) over USB. THE RADIO TRANSMITS.

  smstest.py --elf callerid.elf --hz 433450000 [--count 10] [--gap 20] [--to 262993] [--execute]

Set the radio to the DMR channel first; stay at it: a licensed operator has to be there. --hz: the receive frequency it must be on, checked before
each text. Without --execute: only shows the state. One text at a time, the next one --gap seconds after the last has ended. It stops by
itself at the first text that needed a second try or was not delivered (--keep-going: not then), when the channel is changed and with
Ctrl-C. The steps of each text are appended to --log.

--boots N: the case right after switching on. Waits until the radio is switched off and on again, sends --count texts (then 2 unless given) as
early as it can, and waits for the next time, N times in all.
"""
import argparse
import os
import struct
import sys
import termios
import time

import smslog
import thd74dbg

MAX_COUNT, MIN_GAP = 50, 10
LOST = (OSError, TimeoutError, RuntimeError, ValueError, struct.error, termios.error)     # switched off, or still starting


class Radio:
    def __init__(self, port, elf):
        self.s = thd74dbg.open_port(port)
        self.a = {k: smslog.symbol(elf, k) for k in ('sms_log', 'sms_req', 'sms_new', 'sms_busy', 'mmdvm_term', 'mmdvm_hot')}

    def rd(self, a, n):
        return b''.join(bytes.fromhex(thd74dbg.cmd(self.s, f'ZR {a + o:08X},{min(56, n - o):X}')[3:]) for o in range(0, n, 56))

    def wr(self, a, d):
        for o in range(0, len(d), 32):
            thd74dbg.cmd(self.s, f'ZW {a + o:08X},{d[o:o + 32].hex().upper()}')

    def state(self):
        """(receive Hz of the PTT band, slot, problem or None)"""
        b = self.rd(0xC235E2F8, 1)[0] & 1
        hz = struct.unpack('<I', self.rd(0xC235C1A0 + 0x28 * b, 4))[0]
        magic, mode, _, my = struct.unpack('<4I', self.rd(0x80001F80, 16))
        cls = self.rd(0xC235D3C8 + 0x14 * b + 2, 1)[0]
        bad = None
        if self.rd(self.a['mmdvm_term'], 1)[0] or self.rd(self.a['mmdvm_hot'], 1)[0]:
            bad = 'menu 997 MMDVM is on'
        elif magic != 0x54524D44 or mode & 0xFF != 1 or cls not in (2, 3):
            bad = 'the PTT band is not on a DMR channel'
        elif not my:
            bad = 'no DMR ID set (menu 993)'
        return hz, mode >> 16 & 0xFF, bad

    def busy(self):
        return self.rd(self.a['sms_new'], 1)[0] or self.rd(self.a['sms_busy'], 1)[0]

    def steps(self, first=None):
        """number of steps so far; with first: (number, raw entries from there on)"""
        magic, n = struct.unpack('<2I', self.rd(self.a['sms_log'], 8))
        if magic != smslog.MAGIC:
            sys.exit('no log there: another ARM image than this elf?')
        if first is None:
            return n
        return n, [self.rd(self.a['sms_log'] + 8 + 56 * (k & 63), 56) for k in range(max(first, n - 64), n)]

    def send(self, dst, text):                          # as pager_tx.c sms_start
        t = text.encode('ascii')[:0x42]
        self.wr(self.a['sms_req'], struct.pack('<I', dst) + t + bytes(0x43 - len(t)))
        self.wr(self.a['sms_new'], b'\x01')
        self.wr(0x80001EBC, b'\x01\0\0\0')              # DSP_TICK


def verdict(raw):
    """(tries, delivered: True / False / None = no end seen, seconds from off the air to the answer)"""
    tries, done, air, wait = 0, None, None, None
    for r in raw:
        t, ev = struct.unpack('<2I', r[:8])
        k, a = ev >> 24, ev & 0xFFFFFF
        if k == 2 and a == 3 << 8:                      # our text was on the air (not: put off, or no repeater answered)
            tries += 1
            air = t
        elif k == 5 and air is not None:
            wait = (t - air) / 1000
        elif k == 8 and a >> 8 & 0xFF == 1:
            done = bool(a & 1)
    return tries, done, wait


def one(r, a, name):
    """send a text and wait for its end: 'ok', 'miss' or 'stop'"""
    hz, _, bad = r.state()
    if bad or hz != a.hz:
        print(f'Stopped: {bad or f"the radio is on {hz} Hz"}')
        return 'stop'
    if r.busy():
        print('Stopped: another text is still on its way')
        return 'stop'
    first = r.steps()
    clock = struct.unpack('<I', r.rd(0x80001EC4, 4))[0] / 1000
    r.send(a.to, f'Test {name}')
    end = time.time() + 150                             # the radio gives up after 120 s
    time.sleep(1)
    while r.busy() and time.time() < end:
        time.sleep(1)
    time.sleep(0.5)
    _, raw = r.steps(first)
    tries, ok, wait = verdict(raw)
    line = f'{time.strftime("%H:%M:%S")} text {name} ({clock:.0f} s after switching on): ' + (
        'delivered' if ok else 'NOT DELIVERED' if ok is False else 'NO END SEEN') + f', {tries} tries' + (
        f', answer after {wait:.2f} s' if wait is not None else '')
    print(line, flush=True)
    with open(a.log, 'a') as f:
        f.write(line + '\n')
        prev = None
        for e in raw:
            t, prev = smslog.entry(e, prev)
            f.write(t + '\n')
    return 'ok' if ok and tries == 1 else 'miss'


def radio_port(where=None):
    """the radio's port if it is there; where: only the one on that USB socket (the port's name can change with a restart)"""
    from serial.tools import list_ports
    found = [p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x2166, 0x600B) and where in (None, p.location)]
    if len(found) > 1:
        sys.exit('more than one radio connected: give --port')
    return found[0] if found else None


def socket_of(port):
    """the USB socket of the radio given with --port, by any name of it (tty / cu, a link)"""
    from serial.tools import list_ports
    name = os.path.realpath(port).replace('/dev/tty.', '/dev/cu.')
    for p in list_ports.comports():
        if (p.vid, p.pid) == (0x2166, 0x600B) and p.location and os.path.realpath(p.device) == name:
            return p.location
    sys.exit(f'no TH-D74 on {port}: switch it on first')


def next_boot(a, limit=1800):
    """wait for off and on again; the radio once it can send (on its DMR channel), or None"""
    end = time.time() + limit
    while radio_port(a.where):
        if time.time() > end:
            return None
        time.sleep(0.2)
    print('  off', flush=True)
    while time.time() < end:
        port = radio_port(a.where)
        if port:
            try:
                r = Radio(port, a.elf)
                r.steps()
                hz, _, bad = r.state()
                if not bad and hz == a.hz:
                    return r
                r.s.close()
            except LOST:
                pass                                    # still starting
        time.sleep(0.5)
    return None


def boots(a):
    miss = sent = 0
    a.where = socket_of(a.port) if a.port else None
    for b in range(1, a.boots + 1):
        print(f'Start {b} of {a.boots}: switch the radio off and on again', flush=True)
        r = next_boot(a)
        if not r:
            print('Stopped: no restart seen, or not on the channel')
            return 2
        for i in range(1, a.count + 1):
            try:
                res = one(r, a, f'{b}.{i}')
            except LOST:
                print(f'  switched off before text {b}.{i} was through: not counted', flush=True)
                break
            if res == 'stop':
                return 2
            sent += 1
            miss += res == 'miss'
            if i < a.count:
                time.sleep(a.gap)
        try:
            r.s.close()
        except LOST:
            pass
    print(f'{sent - miss} of {sent} delivered at the first try')
    return 1 if miss else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--port')
    ap.add_argument('--hz', type=int, required=True)
    ap.add_argument('--count', type=int)
    ap.add_argument('--gap', type=float, default=20)
    ap.add_argument('--boots', type=int, default=0)
    ap.add_argument('--to', type=int, default=262993)
    ap.add_argument('--log', default='smstest.log')
    ap.add_argument('--keep-going', action='store_true')
    ap.add_argument('--execute', action='store_true')
    a = ap.parse_args()
    a.count = a.count or (2 if a.boots else 10)
    if not 1 <= a.count * max(a.boots, 1) <= MAX_COUNT or a.gap < MIN_GAP:
        sys.exit(f'--count 1..{MAX_COUNT}, --gap at least {MIN_GAP}')
    if a.boots and a.execute:
        return boots(a)
    r = Radio(a.port, a.elf)
    hz, slot, bad = r.state()
    print(f'{hz / 1e6:.4f} MHz, TS{slot}' + (f': {bad}' if bad else ''), f'| {r.steps()} steps logged | busy: {bool(r.busy())}')
    if not a.execute:
        print('Nothing sent (no --execute).')
        return 0
    good = 0
    for i in range(1, a.count + 1):
        res = one(r, a, str(i))
        if res == 'stop':
            return 2
        if res == 'ok':
            good += 1
        elif not a.keep_going:
            print(f'Stopped: here is one. Steps in {a.log}')
            return 1
        if i < a.count:
            time.sleep(a.gap)
    print(f'{good} of {a.count} delivered at the first try')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit('\nStopped. A text already handed over still goes out.')
