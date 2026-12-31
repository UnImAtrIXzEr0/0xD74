#!/usr/bin/env python3
"""logo_check.py: packs the power-on logo, a photo-like and a one-colour image, unpacks each with src/arm/logo.c, compares."""
import os
import random
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'tools'))
from boot_logo import from565                                          # noqa: E402

with tempfile.TemporaryDirectory() as t:
    random.seed(1)
    photo, one = Image.new('RGB', (240, 180)), Image.new('RGB', (240, 180), (250, 10, 20))
    photo.putdata([(x, y, (x * y + random.randrange(40)) % 256) for y in range(180) for x in range(240)])
    photo.save(f'{t}/photo.png')
    one.save(f'{t}/one.png')
    for name in (os.path.join(HERE, '..', 'arm', 'boot_logo.png'), f'{t}/photo.png', f'{t}/one.png'):
        subprocess.run([sys.executable, os.path.join(HERE, '..', '..', 'tools', 'boot_logo.py'), '--full', f'{t}/l.bin', '--image', name],
                       check=True, stdout=subprocess.DEVNULL)
        subprocess.run([os.environ.get('CC', 'cc'), '-O1', '-Wall', '-fsanitize=address,undefined', f'-DLOGO_BIN="{t}/l.bin"', '-o', f'{t}/x',
                        os.path.join(HERE, 'logo_test.c')], check=True)
        subprocess.run([f'{t}/x', f'{t}/scr'], check=True)
        got = struct.unpack('<43200H', open(f'{t}/scr', 'rb').read())
        want = Image.open(f'{t}/l.png').convert('RGB')                 # the preview, twice the size
        assert all(from565(got[y * 240 + x]) == want.getpixel((2 * x, 2 * y)) for y in range(180) for x in range(240)), name
        print('ok', os.path.basename(name), os.path.getsize(f'{t}/l.bin'), 'bytes')
