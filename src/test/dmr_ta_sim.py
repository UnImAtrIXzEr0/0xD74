#!/usr/bin/env python3
"""DMR talker alias through the whole DSP hook and the ARM's own code (needs ./dmr_ta_test and ./hook_sim):
calls with an alias as baseband (dmr_ta_test wave) into hook_sim, which prints what the ARM would show.

  python3 dmr_ta_sim.py

Each case: format, text, an LC in every n-th superframe, a second text from the middle of the call on, service options,
and what has to come out: the last text shown, and as many voice frames played as of the same call without an alias (an
encrypted call stays silent also while the alias leaves it without an embedded LC for 0.7 to 1.8 s)."""
import os, re, subprocess, sys, tempfile

CASES = [
    (0, 'DB2OE Dennis JO43', 2, None, 0, 'DB2OE Dennis JO43'),
    (0, 'DL1ABC Alexander Berlin JO62QMx', 5, None, 0, 'DL1ABC Alexander Berlin JO62QMx'),    # four blocks in a row
    (3, 'DB2OE J\u00f6rg', 2, 'DB2OE M\u00fcller', 0, 'DB2OE Mueller'),   # block 1 is the same in both texts
    (6, 'DB2OE J\u00f6rg M\u00fc\u00dfig K\u00f6ln', 3, None, 0, 'DB2OE Joerg Muessig Koeln'),   # UTF-8, length in octets
    (1, 'D', 2, None, 0, 'D'),
    (0, 'DL1ABC Alexander Berlin', 2, None, 0x40, 'DL1ABC Alexander Berlin'),
    (0, 'DL1ABC Alexander Berlin', 5, None, 0x40, 'DL1ABC Alexander Berlin'),
]
here = os.path.dirname(os.path.abspath(__file__))
bad = 0
with tempfile.TemporaryDirectory() as d:
    base = {}                                    # voice frames played of the same call without an alias
    for band in 'AB':
        for svc in (0, 0x40):
            wav = os.path.join(d, 'n.wav')
            subprocess.run([os.path.join(here, 'dmr_ta_test'), 'wave', wav, '0', 'x', '1'], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, TA_SVC=str(svc)))
            out = subprocess.run([os.path.join(here, 'hook_sim'), wav, os.path.join(d, 'u.wav'), os.path.join(d, 's.wav'), band],
                                 check=True, capture_output=True, text=True).stdout
            base[band, svc] = int(re.search(r'vocoder: frames in (\d+)', out).group(1))
            if 'talker alias' in out or (svc == 0) != (base[band, svc] > 400):
                bad += 1; print(f'FAIL band {band} svc {svc:#x} without an alias: {base[band, svc]} voice frames')
    for band in 'AB':
        for fmt, text, every, text2, svc, want in CASES:
            wav = os.path.join(d, 'a.wav')
            cmd = [os.path.join(here, 'dmr_ta_test'), 'wave', wav, str(fmt), text, str(every)] + ([text2] if text2 else [])
            subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, env=dict(os.environ, TA_SVC=str(svc)))
            out = subprocess.run([os.path.join(here, 'hook_sim'), wav, os.path.join(d, 'u.wav'), os.path.join(d, 's.wav'), band],
                                 check=True, capture_output=True, text=True).stdout
            shown = re.findall(r'DMR talker alias band (\d) from (\d+): block \d -> "(.*)" \(callsign', out)
            frames = int(re.search(r'vocoder: frames in (\d+)', out).group(1))
            ok = bool(shown) and shown[-1] == (str('AB'.index(band)), '2621234', want) and frames == base[band, svc]
            others = [s[2] for s in shown if s[2] not in (want, 'DB2OE Joerg')]
            ok = ok and not others
            bad += not ok
            print(f"{'ok  ' if ok else 'FAIL'} band {band} format {fmt} every {every} svc {svc:#x}: "
                  f"{[s[2] for s in shown]}, {frames} voice frames")
print('FAILED' if bad else 'PASS')
sys.exit(1 if bad else 0)
