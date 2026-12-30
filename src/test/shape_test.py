#!/usr/bin/env python3
"""P25 and NXDN pulses against the other side's filter of the standard: error at the symbol instants (needs numpy).
  python3 shape_test.py  -> PASS"""
import os
import re
import numpy as np

D = os.path.dirname(os.path.abspath(__file__)) + '/../'


def taps(name, h):
    m = re.search(name + r'\[[A-Z0-9_]+\] = \{(.*?)\};', open(D + h).read(), re.S)
    return np.array([float(x) for x in re.findall(r'-?\d\.\d+e[+-]\d+', m[1])])


def response(p, n):
    h = len(p) // 2
    return np.fft.fft(np.r_[p[h:], np.zeros(n - len(p)), p[:h]]).real


bad = 0
rng = np.random.default_rng(1)
for name, h, rate, edge, side in (('p25_shape_taps', 'p25_shape.h', 4800, 2880, 'p25'), ('nxdn_tx_taps', 'nxdn_shape.h', 2400, 1440, 'tx')):
    if not os.path.exists(D + h):              # one of the two taken back
        print(name, 'not here')
        continue
    sps = 48000 // rate
    n = 4096 * sps
    f = abs(np.fft.fftfreq(n, 1 / 48000))
    inband = f < edge
    sinc = np.sinc(np.minimum(f, edge) / rate)
    rrc = np.where(f < 0.4 * rate, 1, np.sqrt(np.clip(0.5 + 0.5 * np.cos(np.pi * (np.minimum(f, edge) / rate - 0.4) / 0.2), 0, 1)))
    # the other side: P25 integrate and dump; NXDN receiver RRC / sinc
    other = inband * {'p25': sinc, 'tx': rrc / sinc}[side]
    s = rng.choice([-3., -1., 1., 3.], 4096)
    x = np.zeros(n)
    x[::sps] = s * sps
    y = np.fft.ifft(np.fft.fft(x) * response(taps(name, h), n) * other).real[::sps]
    g = (y @ s) / (s @ s)
    e = 100 * np.sqrt(np.sum((y / g - s) ** 2) / (s @ s))
    # NXDN takes half of the sinc only (tools/nxdn_shape.py): 7 % of the rms (5 % of the outer) level, 10 % high
    ok = e < {'p25': 2.5, 'tx': 7.5}[side] and abs(g - {'p25': 1, 'tx': 1.10}[side]) < 0.02
    bad += not ok
    print(f'{name}: symbol error {e:.1f} % rms, level {g:.3f} {"ok" if ok else "FAIL"}')
print('FAIL' if bad else 'PASS')
raise SystemExit(bad)
