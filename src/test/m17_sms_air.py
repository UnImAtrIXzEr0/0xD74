#!/usr/bin/env python3
"""An M17 text (Packet Mode, SMS) through the whole DSP hook, both ways: sent by one simulated radio as a job on an M17 channel,
its modulator output into another one's receiver. Also the test signal (UR "M17BERT") and that a voice key-up is none of it.
make hook_sim && python3 m17_sms_air.py  -> PASS"""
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
def air(t, x, noise=0.0):
    y = np.concatenate([np.zeros(9600), x, np.zeros(24000)]) + np.random.default_rng(1).normal(0, noise + 1, len(x) + 33600)
    put(t + '/rx.wav', np.clip(y, -32768, 32767))
    return sim(t, t + '/rx.wav')

with tempfile.TemporaryDirectory() as t:
    put(t + '/in.wav', np.zeros(48000 * 6))
    # the channel's own destination (UR M17ECHO), Channel Access Number 7; then a destination of its own
    for ric, text, dst in ((0, TEXT, 'ECHO'), (1, 'DB0WIZ   ' + TEXT, 'DB0WIZ'), (1, 'N0CALL/P ' + 'x', 'N0CALL/P')):
        o = sim(t, t + '/in.wav', SIM_TXCFG='4,0,7,0,N0CALL', SIM_M17DST='ECHO', SIM_PAGE='%d,1024,%s' % (ric, text), SIM_DVTX='400,6000,' + t + '/tx.raw', SIM_REL='100')
        st = int(re.search(r'page status ([0-9a-f]+)', o)[1], 16); assert st == 0x100, (hex(st), o)
        x = np.fromfile(t + '/tx.raw', np.int16).astype(float)
        e = np.abs(x).reshape(-1, 480).max(1); on = np.flatnonzero(e > 300)
        frames = (len(text) - 9 * ric + 4 + 24) // 25
        print('to %s: modulated %.2f .. %.2f s, %d packet frames expected' % (dst, on[0] / 100, on[-1] / 100, frames))
        rms = float(np.sqrt(np.mean(x[on[0] * 480 + 4800:on[0] * 480 + 9600] ** 2)))
        for noise in (0, rms * 0.35):
            o = air(t, x, noise)
            got = [l for l in o.splitlines() if 'M17' in l]
            print('  noise %.0f:' % noise, got)
            want = text[9 * ric:]
            assert '[arm] M17 text band 1 from N0CALL to %s: "%s"' % (dst, want) in o, o
            assert len(got) == 1
    # a job with nothing to send (a destination that is no callsign): refused, nothing modulated as M17
    o = sim(t, t + '/in.wav', SIM_TXCFG='4,0,7,0,N0CALL', SIM_M17DST='ECHO', SIM_PAGE='1,1024,DB0WIZ!  x', SIM_DVTX='400,3000,' + t + '/tx.raw', SIM_REL='100')
    st = int(re.search(r'page status ([0-9a-f]+)', o)[1], 16); assert st == 0x101, hex(st)
    assert 'M17' not in air(t, np.fromfile(t + '/tx.raw', np.int16).astype(float))
    # the job on a channel that is not M17: refused as "wrong mode"
    o = sim(t, t + '/in.wav', SIM_TXCFG='1,3,2,91', SIM_SRC='2621234', SIM_PAGE='0,1024,' + TEXT, SIM_DVTX='400,3000,' + t + '/tx.raw', SIM_REL='100')
    st = int(re.search(r'page status ([0-9a-f]+)', o)[1], 16); assert st == 0x103, hex(st)
    # the user's own key-up while no job is there: a voice call as ever (no packet); the receiver shows no text
    o = sim(t, t + '/in.wav', SIM_TXCFG='4,0,7,0,N0CALL', SIM_M17DST='ECHO', SIM_DVTX='400,3000,' + t + '/tx.raw', SIM_REL='100')
    o = air(t, np.fromfile(t + '/tx.raw', np.int16).astype(float))
    assert 'M17 text' not in o and 'M17 call text' not in o
    # the same with our position in it (Hannover, 52.375 N 9.732 E): the receiver's line, as seen from Berlin
    o = sim(t, t + '/in.wav', SIM_TXCFG='4,0,7,0,N0CALL', SIM_M17DST='ECHO', SIM_POS='10,31425000,5839200', SIM_DVTX='400,3000,' + t + '/tx.raw', SIM_REL='100')
    o = air(t, np.fromfile(t + '/tx.raw', np.int16).astype(float))
    m = re.findall(r'M17 position band \d from (\S+): "([^"]*)"', o)
    print('position:', m)
    assert m == [('N0CALL', 'JO42UJ 249km W')], o
    # UR "M17BERT": frames with the BERT sync word (0xDF55: -3 +3 -3 -3 +3 +3 +3 +3) every 40 ms, no call at the receiver
    o = sim(t, t + '/in.wav', SIM_TXCFG='4,0,0,0,N0CALL', SIM_M17DST='BERT', SIM_DVTX='400,4000,' + t + '/tx.raw', SIM_REL='100')
    x = np.fromfile(t + '/tx.raw', np.int16).astype(float)
    pat = np.repeat(np.array([-3, 3, -3, -3, 3, 3, 3, 3], float), 10)
    c = np.correlate(x, pat, 'valid'); c /= np.abs(c).max()
    k = int(np.argmax(c)) % 1920
    at = c[k::1920]
    on = np.flatnonzero(at > 0.9)
    print('BERT: the sync word at %d of %d places 40 ms apart, %d in a row' % (len(on), len(at), on[-1] - on[0] + 1))
    assert len(on) >= 40 and on[-1] - on[0] + 1 == len(on)
    assert 'M17' not in air(t, x)
print('PASS')
