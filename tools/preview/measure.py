""" Numeric probe of a reactor picture: circle, ring windows, frame edges, lamps.
    Run: python -I measure.py <image>                                                    """
import sys, math
from collections import deque
from PIL import Image

im = Image.open(sys.argv[1]).convert('RGB')
W, H = im.size
px = im.load()


def lum(p): return (p[0] * 299 + p[1] * 587 + p[2] * 114) // 1000


# A. circle: bounding box of everything not black
x0, x1, y0, y1 = W, 0, H, 0
for y in range(H):
    for x in range(W):
        if lum(px[x, y]) > 14:
            x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y)
cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
R = ((x1 - x0) + (y1 - y0)) / 4
print('A size', W, H, 'bbox', x0, x1, y0, y1, 'centre (%.1f,%.1f)' % (cx, cy), 'R %.1f' % R)


def at(x, y): return px[int(round(x)), int(round(y))]


def pol(a, r): return cx + r * math.sin(math.radians(a)), cy - r * math.cos(math.radians(a))


# B. ring windows: bright angular runs in the band 0.70R..0.97R
def bright(p): return lum(p) > 170 and min(p) > 120


def ang_frac(a):
    n = m = 0
    r = 0.70 * R
    while r <= 0.97 * R:
        X, Y = pol(a, r)
        if 0 <= X < W and 0 <= Y < H:
            m += 1
            if bright(at(X, Y)): n += 1
        r += 0.5
    return n / max(1, m)


runs, cur = [], None
for i in range(720):
    if ang_frac(i / 2) > 0.3:
        cur = [i, i] if cur is None else [cur[0], i]
    elif cur is not None:
        runs.append(cur); cur = None
if cur is not None: runs.append(cur)
if len(runs) > 1 and runs[0][0] == 0 and runs[-1][1] == 719:
    runs[0][0] = runs[-1][0] - 720; del runs[-1]
print('B windows: centre angle (from top, cw), width, radial in..out, colour')
for a0, a1 in runs:
    ac = (a0 + a1) / 4
    rs = [0.60 * R + 0.5 * i for i in range(int(0.40 * R * 2))]
    rb = [r for r in rs if bright(at(*pol(ac, r)))]
    col = '#%02x%02x%02x' % at(*pol(ac, (rb[0] + rb[-1]) / 2)) if rb else '-'
    print('   %6.1f  %5.1f   %s  %s' % (ac % 360, (a1 - a0) / 2,
          '%.3f..%.3f' % (rb[0] / R, rb[-1] / R) if rb else '-', col))


# C. run-length colour classes along the axes
def cls(p):
    L = lum(p); r, g, b = p
    if L < 20: return 'K'
    if min(p) > 150: return 'W'
    if max(p) - min(p) < 45: return 'g' if L < 120 else 'w'
    if b > r + 40: return 'B' if g < 190 else 'C'
    return '?'


def rle(pts):
    out, s = [], 0
    for i in range(1, len(pts) + 1):
        if i == len(pts) or cls(pts[i][1]) != cls(pts[s][1]):
            seg = pts[s:i]; n = len(seg)
            m = tuple(sum(p[1][k] for p in seg) // n for k in range(3))
            out.append('%s[%d-%d]%02x%02x%02x' % ((cls(seg[0][1]), seg[0][0], seg[-1][0]) + m))
            s = i
    return ' '.join(out)


X, Y = int(round(cx)), int(round(cy))
print('C vertical x=%d:' % X, rle([(y, px[X, y]) for y in range(H)]))
print('C horizontal y=%d:' % Y, rle([(x, px[x, Y]) for x in range(W)]))
print('C vertical x=%d:' % (X - int(0.16 * R)), rle([(y, px[X - int(0.16 * R), y]) for y in range(H)]))


# E. frame: outer / inner edge of the dark band above the plasma, per column
def is_dark(p): return lum(p) < 105 and max(p) - min(p) < 70
def is_plasma(p): return p[2] > 140 and p[2] > p[0] + 50 and lum(p) > 105


def fit(pts):
    n = len(pts); sx = sum(p[0] for p in pts); sy = sum(p[1] for p in pts)
    sxx = sum(p[0] * p[0] for p in pts); sxy = sum(p[0] * p[1] for p in pts)
    d = n * sxx - sx * sx
    return None if abs(d) < 1e-6 else ((sy * sxx - sx * sxy) / d, (n * sxy - sx * sy) / d)


edge_in, edge_out = [], []
for x in range(int(cx - 0.80 * R), int(cx + 0.80 * R) + 1, 6):
    yin = None
    for y in range(int(cy - 0.55 * R), H):
        if is_plasma(px[x, y]): yin = y; break
    if yin is None: continue
    y = yin
    while y > 0 and is_dark(px[x, y - 1]): y -= 1
    edge_in.append((x, yin)); edge_out.append((x, y))
tops = [p[1] for p in edge_out if abs(p[0] - cx) < 0.25 * R]
ytop = sorted(tops)[len(tops) // 2] if tops else None
tins = [p[1] for p in edge_in if abs(p[0] - cx) < 0.25 * R]
ytopin = sorted(tins)[len(tins) // 2] if tins else None
print('E top edge outer y %s inner y %s  (rel centre: %.3f %.3f)' % (ytop, ytopin, (ytop - cy) / R, (ytopin - cy) / R))
print('E frame colour', '#%02x%02x%02x' % at(cx, (ytop + ytopin) / 2))
for name, pts in (('outer', edge_out), ('inner', edge_in)):
    base = ytop if name == 'outer' else ytopin
    for side, sgn in (('L', -1), ('R', 1)):
        sel = [(x, y) for x, y in pts if (x - cx) * sgn > 0.30 * R and base + 18 < y < base + 0.62 * R]
        if len(sel) < 4: continue
        f = fit(sel)
        if f: print('E %s side %s: y = %.3f + %.4f x   (x at top-edge level %.1f)' % (name, side, f[0], f[1], (base - f[0]) / f[1]))
apex = []
for y in range(int(cy + 0.3 * R), min(H, int(cy + 0.98 * R)), 5):
    xs = [x for x in range(int(cx - 0.30 * R), int(cx + 0.30 * R)) if is_plasma(px[x, y])]
    if xs: apex.append((y, min(xs), max(xs)))
print('E apex rows (y, plasma x range):', ' '.join('%d:%d-%d' % a for a in apex[-8:]))
ytip = apex[-1][0] if apex else int(cy)
while ytip + 1 < H and lum(px[X, ytip + 1]) > 14: ytip += 1
print('E frame tip y %d (rel %.3f)' % (ytip, (ytip - cy) / R))


# F. white blobs: lamps, core, inner outline
def is_white(p): return min(p) > 140 and lum(p) > 170


seen = [[False] * W for _ in range(H)]
comps = []
for y in range(H):
    for x in range(W):
        if not seen[y][x] and is_white(px[x, y]):
            q = deque([(x, y)]); seen[y][x] = True; pts = []
            while q:
                a, b = q.popleft(); pts.append((a, b))
                for da, db in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    u, v = a + da, b + db
                    if 0 <= u < W and 0 <= v < H and not seen[v][u] and is_white(px[u, v]):
                        seen[v][u] = True; q.append((u, v))
            comps.append(pts)
comps.sort(key=lambda c: -len(c))
print('F white blobs:', len(comps))
for c in comps:
    if len(c) < 40: continue
    mx = sum(p[0] for p in c) / len(c); my = sum(p[1] for p in c) / len(c)
    print('   n=%4d centre (%.1f,%.1f) rel (%.3f,%.3f) bbox %d-%d x %d-%d' % (
        len(c), mx, my, (mx - cx) / R, (my - cy) / R,
        min(p[0] for p in c), max(p[0] for p in c), min(p[1] for p in c), max(p[1] for p in c)))


# G. radial colour samples
print('G radial colours (angle from top: r/R=hex ...)')
for a in (0, 20, 45, 70, 90, 110, 135, 160, 180):
    row = []
    for k in range(1, 15):
        r = k * 0.05 * R
        row.append('%.2f=#%02x%02x%02x' % ((r / R,) + at(*pol(a, r))))
    print('   %3d: %s' % (a, ' '.join(row)))
gap = [a for a in range(0, 360, 3) if all(not bright(at(*pol(a, r))) for r in (0.78 * R, 0.86 * R, 0.93 * R))]
if gap:
    a = min(gap, key=lambda t: abs(t - 90)) if any(abs(t - 90) < 20 for t in gap) else gap[0]
    print('G housing colour', '#%02x%02x%02x' % at(*pol(a, 0.86 * R)), 'outside', '#%02x%02x%02x' % at(*pol(a, 1.04 * R)))
