#!/usr/bin/env python3
"""Draws the README's illustrations of the radio's screen (docs/images/gen_*.png).

  readme_screens.py FONT_REGULAR.ttf FONT_BOLD.ttf OUTDIR

They are drawings, not photos and not screen copies: a free font and shapes of our own stand in for Kenwood's, and every
callsign, frequency and ID is made up. The texts are the ones src/arm/ui.c builds. Each picture says so at its bottom.
Font used: Archivo Narrow (SIL Open Font License). The power-on screen is the exception: its pixels are those of
src/arm/boot_logo.png in the display's 16-bit colours.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

from boot_logo import from565, rgb565

W, H, FOOT = 480, 360, 28
REG, BOLD, OUT = sys.argv[1:4]
LOGO = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'arm', 'boot_logo.png')
BLACK, WHITE, GREY = (0, 0, 0), (255, 255, 255), (150, 158, 160)
BAR, POPUP, KEY = (64, 176, 72), (38, 98, 84), (24, 62, 150)


def font(size, bold=False):
    return ImageFont.truetype(BOLD if bold else REG, size)


class Screen:
    def __init__(self, note, bg=BLACK):
        self.im = Image.new('RGB', (W, H + FOOT), (244, 236, 219))
        self.d = ImageDraw.Draw(self.im)
        self.d.rectangle((0, 0, W - 1, H - 1), fill=bg)
        self.d.text((W // 2, H + FOOT // 2), note, font=font(17), fill=(60, 56, 48), anchor='mm')

    def text(self, x, y, s, size, bold=False, fill=WHITE, anchor='ls'):
        self.d.text((x, y), s, font=font(size, bold), fill=fill, anchor=anchor)

    def status(self):
        self.text(W // 2, 30, '12:34', 30, True, anchor='ms')
        self.d.rounded_rectangle((436, 10, 464, 28), 3, outline=WHITE, width=2)
        self.d.rectangle((465, 15, 468, 23), fill=WHITE)
        self.d.rectangle((440, 14, 456, 24), fill=BAR)

    def meter(self, x, y, w, level):
        n = 10
        for i in range(n):
            a = x + i * w // n
            self.d.rectangle((a, y, a + w // n - 4, y + 14), fill=BAR if i < level else (52, 58, 60))

    def keys(self):
        for x, s in ((0, 'Back'), (340, 'OK')):
            self.d.rectangle((x, 324, x + 139, H - 1), fill=KEY)
            self.text(x + 70, 351, s, 27, True, anchor='ms')

    def save(self, name):
        self.im.save(os.path.join(OUT, name), optimize=True)


NOTE = 'Generated illustration, not a screen copy'


def main_screen():
    s = Screen(NOTE)
    s.status()
    s.text(12, 66, 'EL   NFM', 23, True, GREY)
    s.meter(130, 51, 330, 0)
    s.text(12, 126, '145.500', 66, True)
    s.d.line((12, 146, 468, 146), fill=(60, 66, 68), width=2)
    s.d.rounded_rectangle((12, 158, 62, 184), 4, fill=WHITE)
    s.text(37, 179, 'PTT', 21, True, BLACK, 'ms')
    s.text(74, 180, 'EL   DMR', 23, True)
    s.meter(180, 164, 280, 7)
    s.text(12, 244, '433.450', 66, True)
    s.d.line((12, 264, 468, 264), fill=(60, 66, 68), width=2)
    s.text(12, 307, 'DMR TG91 TS2', 40, True)
    s.text(12, 342, 'TG91', 26, fill=GREY)
    s.save('gen_main_dmr.png')


def call(name, line1, line2, my, sfx, ur):
    s = Screen(NOTE)
    s.status()
    s.d.rectangle((8, 42, W - 9, 323), fill=POPUP)
    s.text(26, 94, line1, 46, True)
    s.text(W - 26, 132, line2, 30, anchor='rs')
    s.text(26, 190, my, 54, True)
    s.text(W - 26, 190, '/' + sfx, 40, anchor='rs')
    s.text(26, 244, 'UR: ' + ur, 34)
    s.meter(26, 284, 428, 7)
    s.keys()
    s.save(name)


def power_on():
    s = Screen('The start screen\u2019s artwork, enlarged')
    im = Image.open(LOGO).convert('RGB')
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            px[x, y] = from565(rgb565(*px[x, y]))
    s.im.paste(im.resize((W, H), Image.NEAREST), (0, 0))
    s.save('gen_power_on.png')


power_on()
main_screen()
call('gen_rx_dmr.png', 'Worldwide', 'TS2 CC1', 'N0CALL', 'DMR', 'TG91/2')
call('gen_rx_m17_enc.png', 'M17 ENC', 'CAN 0', 'N0CALL', 'M17', 'M17ALL')
call('gen_rx_m17_data.png', 'M17 DATA', 'CAN 0', 'N0CALL', 'M17', 'M17ALL')
