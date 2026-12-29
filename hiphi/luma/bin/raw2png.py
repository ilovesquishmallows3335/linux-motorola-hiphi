#!/usr/bin/env python3
"""raw2png.py IN.raw WIDTH HEIGHT BYTESPERLINE FOURCC OUT.png [ROTATE]
A quarter size picture of a packed 10 bit frame, colours balanced by eye only."""
import sys
from PIL import Image, ImageOps

inp, w, h, bpl, cc, out = sys.argv[1], *map(int, sys.argv[2:5]), *sys.argv[5:7]
rot = int(sys.argv[7]) if len(sys.argv) > 7 else 0
d = open(inp, 'rb').read()
order = {'gA': 'GRBG', 'RA': 'RGGB', 'BA': 'BGGR', 'GA': 'GBRG'}[cc[1] + 'A'] if cc[0] == 'p' else 'GRBG'
px = 5 if cc[0] == 'p' else 4   # bytes for four pixels; the first four are their high bits
planes = {'R': bytearray(), 'G': bytearray(), 'B': bytearray()}
for y in range(0, h - 3, 4):
    a, b = d[y * bpl:y * bpl + w * px // 4], d[(y + 1) * bpl:(y + 1) * bpl + w * px // 4]
    done = set()
    for c, line in zip(order, (a[0::px], a[1::px], b[0::px], b[1::px])):
        if c not in done:
            planes[c] += line
            done.add(c)
size = (len(planes['R']) // (h // 4), h // 4)
ch, means = [], {}
for c in 'RGB':
    im = Image.frombytes('L', size, bytes(planes[c]))
    lo, hi = im.getextrema()
    means[c] = sum(planes[c]) / len(planes[c])
    print(f'{c}: darkest {lo} brightest {hi} average {means[c]:.1f}')
    ch.append(im)
top = means['G']
ch = [im.point([min(255, int(255 * (max(0, v - 16) * max(top - 16, 1) / max(means[c] - 16, 1) / 239) ** (1 / 2.2)))
                for v in range(256)]) for c, im in zip('RGB', ch)]
img = ImageOps.autocontrast(Image.merge('RGB', ch), cutoff=0.3, preserve_tone=True)
if rot:
    img = img.rotate(-rot, expand=True)
img.save(out)
print('wrote', out, img.size)
