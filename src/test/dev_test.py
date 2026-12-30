#!/usr/bin/env python3
"""Deviation of our modes at the other side's filter, from the first symbol on, with the stock generator's preamble as on the
air (hook_sim SIM_STOCK). 2453 = 1200 Hz. Not P25: hook_sim is built without its voice (its pulse: shape_test.py). Needs numpy.  make hook_sim && python3 dev_test.py  -> PASS"""
import os, subprocess, tempfile, wave
import numpy as np
D = os.path.dirname(os.path.abspath(__file__))
#        SIM_TXCFG, symbol rate, outer deviation, other settings
MODES = {'DMR': ('1,0,2,91', 4800, 1944, {}), 'YSF': ('2,0,0,0,TEST', 4800, 2700, {}), 'NXDN': ('3,0,1,202', 2400, 1050, {}),
         'M17': ('4,0,0,0,TEST', 4800, 2400, {'SIM_M17DST': 'ECHO'})}


def receiver(name, rate, f):
    """frequency response of a standard receiver"""
    a = 0.5 if name == 'M17' else 0.2
    lo, hi = (1 - a) * rate / 2, (1 + a) * rate / 2
    r = np.where(f < lo, 1, np.where(f > hi, 0, np.sqrt(np.clip(0.5 + 0.5 * np.cos(np.pi * (f - lo) / (hi - lo)), 0, 1))))
    return r / np.sinc(np.minimum(f, hi) / rate) if name == 'NXDN' else r


bad = 0
with tempfile.TemporaryDirectory() as tmp:
    w = wave.open(tmp + '/in.wav', 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(2 * 48000 * 3)); w.close()
    for name, (cfg, rate, dev, more) in MODES.items():
        for ms in (132, 13):                      # the frame sync behind the first 100 ms (as on the air), and inside them
            e = dict(os.environ, SIM_TXCFG=cfg, SIM_SRC='2621234', SIM_DVTX='200,5000,' + tmp + '/tx.raw', SIM_STOCK=str(ms), **more)
            r = subprocess.run([D + '/hook_sim', tmp + '/in.wav', tmp + '/u.wav', tmp + '/s.wav', 'B'], env=e, capture_output=True, text=True)
            assert r.returncode == 0, r.stderr
            x = np.fromfile(tmp + '/tx.raw', np.int16)[199 * 24:].astype(float) * 1200 / 2453      # Hz, from our first block on
            x -= 1200 * 0.40                       # the host build's default TX_DV_DC (the release has 0)
            x = np.fft.ifft(np.fft.fft(x) * receiver(name, rate, abs(np.fft.fftfreq(len(x), 1 / 48000)))).real / dev * 3
            sps = 48000 // rate
            lv = []
            for t0 in (0.006, 0.045, 0.3, 1.0):   # before the generator's sync word, behind it, later
                i = int(t0 * 48000); n = int((0.035 if t0 < 0.3 else 0.5) * 48000)
                err = [np.mean((np.abs(np.abs(x[i + p:i + n:sps]) - 2) - 1) ** 2) for p in range(sps)]
                v = x[i + int(np.argmin(err)):i + n:sps]
                q = np.clip(np.round((v + 3) / 2), 0, 3) * 2 - 3
                lv.append((v[abs(v) > 0.3] @ q[abs(v) > 0.3]) / (q[abs(v) > 0.3] @ q[abs(v) > 0.3]))     # not DMR's other slot
            ok = all(abs(l - 1) < 0.035 for l in lv[:2]) and all(abs(l - 1) < 0.02 for l in lv[2:])
            bad += not ok
            print(f'{name:4} preamble {ms:3} ms: level', ' '.join(f'{l:.3f}' for l in lv), 'ok' if ok else 'FAIL')
print('FAIL' if bad else 'PASS')
raise SystemExit(bad > 0)
