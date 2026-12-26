#!/usr/bin/env python3
"""A text over DMR through the whole DSP hook, both ways: sent by one simulated radio, its modulator output into another one's
receiver. make hook_sim && python3 dmr_sms_air.py  -> PASS"""
import os, re, subprocess, tempfile, wave
import numpy as np
D = os.path.dirname(os.path.abspath(__file__))
TEXT = 'Hello from the TH-D74, this is a text of sixty-seven characters 0123'[:67]

def sim(tmp, wav, **env):
    r = subprocess.run([D + '/hook_sim', wav, tmp + '/u.wav', tmp + '/s.wav', 'B'], env=dict(os.environ, **env), capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout
def put(fn, x):
    w = wave.open(fn, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(np.asarray(x, np.int16).tobytes()); w.close()

with tempfile.TemporaryDirectory() as t:
    put(t + '/in.wav', np.zeros(48000 * 8))
    o = sim(t, t + '/in.wav', SIM_TXCFG='1,3,2,91', SIM_SRC='2621234', SIM_SMS='262111,' + TEXT, SIM_DVTX='400,14000,' + t + '/tx.raw', SIM_REL='100')
    print(o.split('simulated')[0].strip())
    assert 'job: 12 bursts, 16 preambles' in o
    st = int(re.search(r'page status ([0-9a-f]+)', o)[1], 16); assert st == 0x100, hex(st)
    x = np.fromfile(t + '/tx.raw', np.int16).astype(float)
    e = np.abs(x).reshape(-1, 480).max(1); on = np.flatnonzero(e > 300)
    print('modulated %.2f .. %.2f s' % (on[0] / 100, on[-1] / 100))
    rms = float(np.sqrt(np.mean(x[len(x) // 4:len(x) // 2] ** 2))); print('signal rms %.0f' % rms)
    for noise in (0, rms * 0.35):                                  # a clean and a noisy path (9 dB in 24 kHz)
        y = np.concatenate([np.zeros(9600), x, np.zeros(24000)]) + np.random.default_rng(1).normal(0, noise + 1, len(x) + 33600)
        put(t + '/rx.wav', np.clip(y, -32768, 32767))
        o = sim(t, t + '/rx.wav', SIM_ME='262111')
        print('noise %.0f:' % noise, [l for l in o.splitlines() if l.startswith(('data', 'text'))].__len__(), 'lines;', [l for l in o.splitlines() if l.startswith('text')])
        assert 'text from 2621234: ' + TEXT in o
        assert len(re.findall(r'^data 6', o, re.M)) == 1 and len(re.findall(r'^data 8', o, re.M)) == 11
    assert 'text from' not in sim(t, t + '/rx.wav', SIM_ME='262112')
print('PASS')
