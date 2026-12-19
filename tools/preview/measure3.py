""" Third probe: window angular extents with the pale fringe included, plus column scans.
    Run: python -I measure3.py <image> <cx> <cy> <R>                                        """
import sys, math
from PIL import Image

im = Image.open(sys.argv[1]).convert('RGB')
W, H = im.size
px = im.load()
cx, cy, R = float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4])


def lum(p): return (p[0] * 299 + p[1] * 587 + p[2] * 114) // 1000


def win(p): return lum(p) > 100 and min(p) > 45


def pol(a, r): return int(round(cx + r * math.sin(math.radians(a)))), int(round(cy - r * math.cos(math.radians(a))))


def frac(a):
    n = m = 0
    r = 0.70 * R
    while r <= 0.99 * R:
        X, Y = pol(a, r)
        if 0 <= X < W and 0 <= Y < H:
            m += 1
            if win(px[X, Y]): n += 1
        r += 0.5
    return n / max(1, m)


runs, cur = [], None
for i in range(720):
    if frac(i / 2) > 0.22:
        cur = [i, i] if cur is None else [cur[0], i]
    elif cur is not None:
        runs.append(cur); cur = None
if cur is not None: runs.append(cur)
if len(runs) > 1 and runs[0][0] == 0 and runs[-1][1] == 719:
    runs[0][0] = runs[-1][0] - 720; del runs[-1]
print('windows (pale fringe included): centre, half-width, radial in..out (/R), in px@466')
for a0, a1 in runs:
    ac = (a0 + a1) / 4
    rs = [r for r in [0.60 * R + 0.5 * k for k in range(int(0.42 * R * 2))] if 0 <= pol(ac, r)[0] < W and 0 <= pol(ac, r)[1] < H and win(px[pol(ac, r)])]
    ri, ro = (rs[0] / R, rs[-1] / R) if rs else (0, 0)
    print('   %6.1f  %5.1f   %.3f..%.3f   %.0f..%.0f' % (ac % 360, (a1 - a0) / 4, ri, ro, ri * 229, ro * 229))


def cls(p):
    L = lum(p)
    return 'K' if L < 25 else 'd' if L < 80 else 'm' if L < 150 else 'B'


def rle(pts):
    out, s = [], 0
    for i in range(1, len(pts) + 1):
        if i == len(pts) or cls(pts[i][1]) != cls(pts[s][1]):
            out.append('%s%d-%d' % (cls(pts[s][1]), pts[s][0], pts[-1][0] if i == len(pts) else pts[i - 1][0]))
            s = i
    return ' '.join(out)


for x in (10, 16, 22, 28, 36, 44, 60):
    col = [(y, px[x, y]) for y in range(60, H)]
    print('col x=%d (y offset 60):' % x, rle(col))
for y in (215, 225, 300, 310):
    row = [(x, px[x, y]) for x in range(0, 150)]
    print('row y=%d (x from 0):' % y, rle(row))
