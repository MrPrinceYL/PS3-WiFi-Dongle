#!/usr/bin/env python3
"""Draws the app icon (ICON0.PNG, 320x176) of the USB Wi-Fi app.
usage: python tools/make_icon.py [out.png]   (needs Pillow and the Segoe UI font of Windows)"""
import math, os, sys
from PIL import Image, ImageDraw, ImageFont

W, H, S = 320, 176, 4          # drawn at S times the size, then scaled down (smooth edges)
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'src', 'eurus_sniffer', 'app', 'ICON0.PNG')
FONT = 'C:/Windows/Fonts/segoeuib.ttf'

img = Image.new('RGB', (W * S, H * S))
d = ImageDraw.Draw(img)
for y in range(H * S):         # vertical gradient, dark blue to near black
    t = y / (H * S)
    d.line([(0, y), (W * S, y)], fill=(int(18 + 10 * (1 - t)), int(40 + 40 * (1 - t)), int(80 + 70 * (1 - t))))

# Wi-Fi symbol: dot and three arcs, centred left
cx, cy = 92 * S, 118 * S
blue = (120, 200, 255)
d.ellipse([cx - 9 * S, cy - 9 * S, cx + 9 * S, cy + 9 * S], fill=blue)
for i, r in enumerate((32, 54, 76)):
    w = 11 * S
    d.arc([cx - r * S, cy - r * S, cx + r * S, cy + r * S], 225, 315, fill=blue, width=w)

# USB plug below-right of the symbol
ux, uy = 150 * S, 112 * S
d.rounded_rectangle([ux, uy, ux + 22 * S, uy + 34 * S], radius=3 * S, fill=(220, 225, 235))
d.rectangle([ux + 4 * S, uy - 14 * S, ux + 18 * S, uy], fill=(170, 178, 190))
d.rectangle([ux + 7 * S, uy - 10 * S, ux + 10 * S, uy - 6 * S], fill=(60, 70, 90))
d.rectangle([ux + 12 * S, uy - 10 * S, ux + 15 * S, uy - 6 * S], fill=(60, 70, 90))
d.line([(ux + 11 * S, uy + 34 * S), (ux + 11 * S, uy + 50 * S)], fill=(220, 225, 235), width=4 * S)

# title text on the right
f1 = ImageFont.truetype(FONT, 38 * S)
f2 = ImageFont.truetype(FONT.replace('segoeuib', 'segoeui'), 22 * S)
d.text((186 * S, 52 * S), 'USB', font=f1, fill=(255, 255, 255))
d.text((186 * S, 96 * S), 'Wi-Fi', font=f1, fill=(255, 255, 255))
d.text((188 * S, 142 * S), 'driver', font=f2, fill=(160, 200, 235))

img.resize((W, H), Image.LANCZOS).save(OUT)
print('wrote', os.path.normpath(OUT))
