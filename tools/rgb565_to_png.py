#!/usr/bin/env python3
"""Convert a 240x320 big-endian RGB565 raw screenshot to PNG.
Usage: rgb565_to_png.py <in.rgb> <out.png> [width] [height]"""
import sys
from PIL import Image

def main():
    if len(sys.argv) < 3:
        print(__doc__); return 2
    raw = open(sys.argv[1], 'rb').read()
    w = int(sys.argv[3]) if len(sys.argv) > 3 else 240
    h = int(sys.argv[4]) if len(sys.argv) > 4 else 320
    if len(raw) < w*h*2:
        raise SystemExit(f'raw too small: {len(raw)} < {w*h*2}')
    im = Image.new('RGB', (w, h))
    px = im.load()
    i = 0
    for y in range(h):
        for x in range(w):
            v = (raw[i] << 8) | raw[i+1]; i += 2
            r = (v >> 11) & 0x1F; g = (v >> 5) & 0x3F; b = v & 0x1F
            px[x, y] = (r * 255 // 31, g * 255 // 63, b * 255 // 31)
    im.save(sys.argv[2])
    print('wrote', sys.argv[2])
    return 0

if __name__ == '__main__':
    sys.exit(main())
