""" Second probe: triangle outline, top edge, spokes, lamps, window profiles.
    Run: python -I measure2.py <image> <cx> <cy> <R> [zoom.png]                        """
import sys, math
from collections import deque
from PIL import Image

im = Image.open(sys.argv[1]).convert('RGB')
W, H = im.size
px = im.load()
cx, cy, R = float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4])


def lum(p): return (p[0] * 299 + p[1] * 587 + p[2] * 114) // 1000


def bright(x, y, t=60): return 0 <= x < W and 0 <= y < H and lum(px[x, y]) > t


out = []
for y in range(66, 350, 3):
    xl = xr = None
    for x in range(52, int(cx)):
        if all(bright(x + k, y) for k in range(8)): xl = x; break
    for x in range(int(2 * cx) - 50, int(cx), -1):
        if all(bright(x - k, y) for k in range(8)): xr = x; break
    out.append('%d:%s-%s' % (y, xl, xr))
print('1 rows y:xl-xr ', ' '.join(out))

out = []
for x in range(30, 345, 6):
    yt = None
    for y in range(66, 200):
        if all(bright(x, y + k) for k in range(8)): yt = y; break
    out.append('%d:%s' % (x, yt))
print('2 top edge x:y ', ' '.join(out))

print('3 dark runs inside (lum<75):')
for y in range(78, 262, 4):
    runs, s = [], None
    for x in range(56, int(2 * cx) - 56):
        d = lum(px[x, y]) < 75
        if d and s is None: s = x
        if not d and s is not None:
            if x - s >= 3: runs.append((s, x - 1))
            s = None
    print('  y=%d:' % y, ' '.join('%d-%d' % r for r in runs))


def is_lamp(p): return p[0] > 40 and p[1] > 150 and p[2] > 180


seen = [[False] * W for _ in range(H)]
comps = []
for y in range(H):
    for x in range(W):
        if not seen[y][x] and is_lamp(px[x, y]):
            q = deque([(x, y)]); seen[y][x] = True; pts = []
            while q:
                a, b = q.popleft(); pts.append((a, b))
                for da, db in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    u, v = a + da, b + db
                    if 0 <= u < W and 0 <= v < H and not seen[v][u] and is_lamp(px[u, v]):
                        seen[v][u] = True; q.append((u, v))
            comps.append(pts)
comps.sort(key=lambda c: (round(sum(p[1] for p in c) / len(c) / 20), sum(p[0] for p in c)))
print('4 warm blobs (lamps): n centre rel bbox')
for c in comps:
    if len(c) < 70: continue
    mx = sum(p[0] for p in c) / len(c); my = sum(p[1] for p in c) / len(c)
    print('   n=%4d (%.1f,%.1f) rel (%.3f,%.3f) bbox %d-%d x %d-%d' % (
        len(c), mx, my, (mx - cx) / R, (my - cy) / R,
        min(p[0] for p in c), max(p[0] for p in c), min(p[1] for p in c), max(p[1] for p in c)))

print('5 windows: angle -> bright radial range /R')
for a in range(0, 360, 2):
    rs = []
    r = 0.60 * R
    while r <= 1.02 * R:
        X, Y = int(cx + r * math.sin(math.radians(a))), int(cy - r * math.cos(math.radians(a)))
        if 0 <= X < W and 0 <= Y < H:
            p = px[X, Y]
            if lum(p) > 150 and min(p) > 100: rs.append(r)
        r += 0.5
    if len(rs) > 6: print('   %3d: %.3f-%.3f' % (a, rs[0] / R, rs[-1] / R))

if len(sys.argv) > 5:
    im.resize((W * 3, H * 3), Image.BICUBIC).save(sys.argv[5])
    print('zoom saved', sys.argv[5])
