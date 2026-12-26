#!/usr/bin/env python3
"""The position packet after a DMR call, through the whole DSP hook (hook_sim), demodulated and taken apart again.
make hook_sim && python3 dmr_data_air.py  -> PASS"""
import os, subprocess, tempfile, wave
import numpy as np
D = os.path.dirname(os.path.abspath(__file__))
SYNC = {0xD5D7F77FD757: 'data', 0x7F7D5DD57DFD: 'voice'}
LAT, LON, SRC = 31509780, 8026620, 2621234

def run(tmp, **env):
    w = wave.open(tmp + '/in.wav', 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(2 * 48000 * 9)); w.close()
    e = dict(os.environ, SIM_TXCFG='1,0,2,91', SIM_SRC=str(SRC), SIM_DVTX='200,16000,' + tmp + '/tx.raw', SIM_REL='4000', **env)
    r = subprocess.run([D + '/hook_sim', tmp + '/in.wav', tmp + '/u.wav', tmp + '/s.wav', 'B'], env=e, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return np.fromfile(tmp + '/tx.raw', np.int16).astype(float)

def rrc(a=0.2, sps=10, n=8):
    t = np.arange(-n * sps, n * sps + 1) / sps + 1e-9
    h = (np.sin(np.pi * t * (1 - a)) + 4 * a * t * np.cos(np.pi * t * (1 + a))) / (np.pi * t * (1 - (4 * a * t) ** 2))
    return h / np.sum(h)

def bursts(x):
    """slice every burst with a data or voice sync: (symbol time of the sync, kind, 264 bits)"""
    out = []; x = np.convolve(x, rrc(), 'same')
    for ph in range(10):
        s = x[ph::10]; pk = np.convolve(np.abs(s), np.ones(24), 'same') / 24 + 1e-9
        d = np.where(s >= 0, np.where(s > pk, 1, 0), np.where(s < -pk, 3, 2))            # +3 01, +1 00, -1 10, -3 11
        for v, kind in SYNC.items():
            want = np.array([v >> (46 - 2 * i) & 3 for i in range(24)]); lv = np.where(want == 1, 3, np.where(want == 3, -3, 0))
            c = np.correlate(s, lv, 'valid')
            for i in np.flatnonzero(c > 0.97 * 3 * np.array([np.sum(np.abs(s[j:j + 24])) for j in range(len(c))])):
                if np.sum(np.abs(s[i:i + 24])) > 24 * 300 and i >= 54 and i + 78 <= len(s): out.append((i * 10 + ph, kind, ph, i))
    out.sort(); res = []
    for t, kind, ph, i in out:
        s = x[ph::10][i - 54:i + 78]; ref = np.mean(np.abs(s[54:78])); q = float(np.std(np.abs(s[54:78]))) / ref
        b = []
        for a in s: b += [(0, 1), (0, 0), (1, 0), (1, 1)][0 if a > ref * 2 / 3 else 1 if a >= 0 else 2 if a > -ref * 2 / 3 else 3]
        if res and t - res[-1][0] < 100:
            if q < res[-1][3]: res[-1] = (t, kind, b, q)
        else: res.append((t, kind, b, q))
    return res

def bptc(b):
    raw = b[:98] + b[166:]; m = [raw[a * 181 % 196] for a in range(196)]
    for r in range(9):                                         # Hamming(15,11,3) rows, (13,9,3) columns: no error allowed
        d = m[r * 15 + 1:r * 15 + 16]
        assert d[11:] == [d[0]^d[1]^d[2]^d[3]^d[5]^d[7]^d[8], d[1]^d[2]^d[3]^d[4]^d[6]^d[8]^d[9], d[2]^d[3]^d[4]^d[5]^d[7]^d[9]^d[10], d[0]^d[1]^d[2]^d[4]^d[6]^d[7]^d[10]]
    for c in range(15):
        d = [m[c + 1 + a * 15] for a in range(13)]
        assert d[9:] == [d[0]^d[1]^d[3]^d[5]^d[6], d[0]^d[1]^d[2]^d[4]^d[6]^d[7], d[0]^d[1]^d[2]^d[3]^d[5]^d[7]^d[8], d[0]^d[2]^d[4]^d[5]^d[8]]
    i = [m[k] for lo, hi in ((4,11),(16,26),(31,41),(46,56),(61,71),(76,86),(91,101),(106,116),(121,131)) for k in range(lo, hi + 1)]
    return bytes(int(''.join(map(str, i[8 * k:8 * k + 8])), 2) for k in range(12))

def crc16(p, mask):
    c = 0
    for v in p[:10]:
        c ^= v << 8
        for _ in range(8): c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return (~c ^ mask) & 0xFFFF == p[10] << 8 | p[11]

def crc32(p):
    c = 0
    for i in range(len(p)):
        c ^= p[i ^ 1] << 24
        for _ in range(8): c = (c << 1 ^ 0x04C11DB7 if c >> 31 else c << 1) & 0xFFFFFFFF
    return c

with tempfile.TemporaryDirectory() as t:
    B = bursts(run(t, SIM_DD='1000,%d,%d' % (LAT, LON)))
    dt = [None if k == 'voice' else int(''.join(map(str, b[98:108][4:8])), 2) for _, k, b, _ in B]
    cc = {int(''.join(map(str, b[98:102])), 2) for _, k, b, _ in B if k == 'data'}
    last = max(i for i, k in enumerate(B) if k[1] == 'voice')
    tail = dt[last + 1:]
    print('after the voice:', tail, ' colour code', cc)
    assert cc == {1} and tail == [2, 2] + [3] * 16 + [6] + [7] * 5
    T = [B[i][0] for i in range(last + 1, len(B))]
    print('burst spacing', sorted({(b - a) / 48 for a, b in zip(T, T[1:])}), 'ms; tail', (T[-1] - T[0]) / 48 + 60, 'ms')
    assert all(abs(b - a - 2880) <= 2 for a, b in zip(T, T[1:]))
    P = [bptc(B[i][2]) for i in range(last + 3, len(B))]
    dst, src = (262999).to_bytes(3, 'big'), SRC.to_bytes(3, 'big')
    for i, p in enumerate(P[:16]): assert p[:4] == bytes((0xBD, 0, 0x80, 21 - i)) and p[4:7] == dst and p[7:10] == src and crc16(p, 0xA5A5), p.hex()
    h, d = P[16], b''.join(P[17:])
    assert crc16(h, 0xCCCC) and h[0] == 2 and h[1] >> 4 == 4 and h[2:5] == dst and h[5:8] == src and h[8] == 0x85
    assert crc32(d[:-4]) == int.from_bytes(d[-4:], 'little')
    ip = d[:-4 - (h[1] & 15)]; l = ip[28:]
    assert ip[0] == 0x45 and int.from_bytes(ip[2:4], 'big') == len(ip) and ip[12:20] == b'\x0c' + src + b'\x0c' + dst and ip[20:24] == b'\x0f\xa1' * 2
    la, lo = int.from_bytes(l[9:13], 'big') * 90 / 2**31, int.from_bytes(l[13:17], 'big', signed=True) * 180 / 2**31
    print('LRRP', l.hex(), '->', round(la, 6), round(lo, 6)); assert abs(la - LAT / 6e5) < 1e-6 and abs(lo - LON / 6e5) < 1e-6
    B = bursts(run(t))                                          # nothing published: the call ends as before
    dt = [None if k == 'voice' else int(''.join(map(str, b[98:108][4:8])), 2) for _, k, b, _ in B]
    last = max(i for i, k in enumerate(B) if k[1] == 'voice'); print('without:', dt[last + 1:]); assert dt[last + 1:] == [2, 2]
print('PASS')
