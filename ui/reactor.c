/* The arc reactor renderer: the Mark VI design of tools/preview/heart.html (the stand), whose
   geometry and palette were measured off the reference photo. The bake is the slow SDF pass
   (once, at boot, both cores): it paints the whole look into a static frame plus a per-pixel
   zone map and collects the emission for the bloom; every frame after that is the static frame
   scaled by a zone level plus the overlays. */
#include "reactor.h"
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define CX (SCR / 2)
#define CY (SCR / 2)

/* ---------- geometry in glass pixels, as in heart.html ---------- */
#define R_HOUSE 229.0f   /* the housing disc */
#define FRAME_W 22.0f    /* the black bars: this far outside the plasma outline */
#define RHO 124.5f       /* inradius of the big triangle the plasma is cut from */
#define Y_TOP 101.0f     /* the plasma's top edge, under the bar */
#define X_CORNER 176.0f  /* the plasma's top corners sit this far from the axis */
#define Y_JOIN 154.0f    /* where the steep corner edge meets the slanted side */
#define CORE_R 66.0f     /* the white core triangle */
#define RING_W 29.0f     /* the blue frame around it: half the growth of its circumradius */
#define RING_R 12.0f     /* the frame's rounded corners */
#define SPOKE_HW 11.0f   /* half the thickness of the spokes and the stem */
#define LAMP_IN 103.0f   /* the lamps lie along a triangle with this inradius */
#define LAMP_RAD 39.0f   /* one lamp's halo */
#define COS30 0.86602540f
#define TAN30 0.57735027f
#define WINS 9

/* the fast-math kit: the ESP32-S3 has no FPU divide or sqrt */
static inline float mx(float a, float b) { return a > b ? a : b; }
static inline float mn(float a, float b) { return a < b ? a : b; }
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float rsqrt(float x)
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x5F375A86u - (u.i >> 1);
    float y = u.f;
    y *= 1.5f - 0.5f * x * y * y;
    y *= 1.5f - 0.5f * x * y * y;
    return y;
}
static inline float sqrt_fast(float x) { return x > 0 ? x * rsqrt(x) : 0; }
static inline float sstep(float a, float b, float x)
{
    float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}

/* ---------- palette (RGB888) ---------- */
/* RB_B is the stand's "Яркость" slider: the whites sink into pale cyan, the plasma loses green, the glow thins */
#define RB_B 0.55f
#define RB_U ((RB_B - 0.3f) / 0.7f)
#define RB_K (0.4f + 0.6f * RB_B)
#define RB_PS (0.5f + 0.5f * RB_B)
#define RB_MIX(a, b) ((a) + ((b) - (a)) * RB_U)

static const float SHADOW[3] = {0, 60, 156}, HALO[3] = {0, 96, 184};
static const float RING_TOP[3] = {0, 134, 196}, RING_BOT[3] = {0, 80, 156}, RING_DARK[3] = {3, 42, 112};
static const float RING_HI[3] = {42, 160, 240}, BAR_EDGE[3] = {79, 180, 248};
static const float CORE_GLOW[3] = {RB_MIX(110, 166), RB_MIX(210, 255), RB_MIX(225, 255)};
static const float CORE_WHITE[3] = {RB_MIX(170, 246), RB_MIX(245, 255), RB_MIX(250, 253)};
static const float WIN_EDGE[3] = {RB_MIX(40, 246), RB_MIX(170, 255), RB_MIX(222, 254)};
static const float WIN_CORE[3] = {RB_MIX(110, 255), RB_MIX(215, 255), RB_MIX(246, 255)};
static const float GLOW[3] = {RB_MIX(40, 111), RB_MIX(150, 228), RB_MIX(205, 250)};
static const float LAMP0[3] = {RB_MIX(90, 242), RB_MIX(225, 255), RB_MIX(250, 255)};
static const float LAMP1[3] = {RB_MIX(40, 180), RB_MIX(210, 255), 255};
static const float LAMP2[3] = {RB_MIX(20, 64), RB_MIX(190, 240), RB_MIX(240, 255)}, LAMP_END[3] = {0, 232, 255};

static inline void mix3(float *a, const float *b, float t)
{
    a[0] += (b[0] - a[0]) * t, a[1] += (b[1] - a[1]) * t, a[2] += (b[2] - a[2]) * t;
}

/* ---------- convex polygons: edges as outward half-planes, optionally rounded corners ---------- */
#define PMAX 16
typedef struct {
    int n;
    float vx[PMAX], vy[PMAX];          /* vertices, shrunk by r */
    float nx[PMAX], ny[PMAX], c[PMAX]; /* edge lines n.p = c, n pointing outward */
    float r, cx, cy, br;               /* corner radius; bounding circle */
} poly_t;

static void poly_start(poly_t *p, float r) { p->n = 0, p->r = r; }
static void poly_add(poly_t *p, float x, float y)
{
    if (p->n < PMAX) p->vx[p->n] = x, p->vy[p->n] = y, p->n++;
}
static void poly_done(poly_t *p)
{
    float cx = 0, cy = 0;
    for (int k = 0; k < p->n; k++) cx += p->vx[k] / p->n, cy += p->vy[k] / p->n;
    float br = 0;
    for (int k = 0; k < p->n; k++) {
        int m = (k + 1) % p->n;
        float ex = p->vx[m] - p->vx[k], ey = p->vy[m] - p->vy[k], l = sqrtf(ex * ex + ey * ey);
        float nx = ey / l, ny = -ex / l; /* either normal; turned to point away from the centre */
        if (nx * (cx - p->vx[k]) + ny * (cy - p->vy[k]) > 0) nx = -nx, ny = -ny;
        p->nx[k] = nx, p->ny[k] = ny, p->c[k] = nx * p->vx[k] + ny * p->vy[k];
        float d = (p->vx[k] - cx) * (p->vx[k] - cx) + (p->vy[k] - cy) * (p->vy[k] - cy);
        if (d > br) br = d;
    }
    p->cx = cx, p->cy = cy, p->br = sqrtf(br) + p->r + 2;
    if (p->r <= 0) return;
    /* the shrunk polygon behind the rounded corners: each edge moves in by r */
    for (int k = 0; k < p->n; k++) {
        int j = (k + p->n - 1) % p->n;
        float a1 = p->nx[j], b1 = p->ny[j], c1 = p->c[j] - p->r, a2 = p->nx[k], b2 = p->ny[k], c2 = p->c[k] - p->r;
        float det = a1 * b2 - a2 * b1;
        if (fabsf(det) > 1e-6f) {
            p->vx[k] = (c1 * b2 - c2 * b1) / det;
            p->vy[k] = (a1 * c2 - a2 * c1) / det;
        }
    }
}
static inline float poly_sdf(const poly_t *p, float x, float y) /* < 0 inside */
{
    float ex = x - p->cx, ey = y - p->cy;
    if (ex * ex + ey * ey > p->br * p->br) return 1e3f;
    float s = -1e9f;
    for (int k = 0; k < p->n; k++) {
        float d = p->nx[k] * x + p->ny[k] * y - (p->c[k] - p->r);
        if (d > s) s = d;
    }
    if (s < 0) return s - p->r;
    float best = 1e9f; /* outside: the distance to the nearest edge of the shrunk polygon */
    for (int k = 0; k < p->n; k++) {
        int m = (k + 1) % p->n;
        float ax = x - p->vx[k], ay = y - p->vy[k], ex2 = p->vx[m] - p->vx[k], ey2 = p->vy[m] - p->vy[k];
        float g = (ax * ex2 + ay * ey2) / (ex2 * ex2 + ey2 * ey2);
        g = clamp01(g);
        float dx = ax - ex2 * g, dy = ay - ey2 * g, d2 = dx * dx + dy * dy;
        if (d2 < best) best = d2;
    }
    return sqrt_fast(best) - p->r;
}
static inline float seg_sdf(float x, float y, float ax, float ay, float bx, float by, float hw)
{
    float ex = bx - ax, ey = by - ay, qx = x - ax, qy = y - ay;
    float t = (qx * ex + qy * ey) / (ex * ex + ey * ey);
    t = clamp01(t);
    float dx = qx - ex * t, dy = qy - ey * t;
    return sqrt_fast(dx * dx + dy * dy) - hw;
}
static inline float rbox(float px, float py, float hw, float hh, float r) /* rounded rect SDF */
{
    float qx = fabsf(px) - hw + r, qy = fabsf(py) - hh + r;
    float ox = mx(qx, 0), oy = mx(qy, 0);
    return sqrt_fast(ox * ox + oy * oy) + mn(mx(qx, qy), 0) - r;
}
static void tri(poly_t *p, float cy, float R, float r) /* equilateral, pointing down, centred on the axis */
{
    poly_start(p, r);
    poly_add(p, CX, cy + R);
    poly_add(p, CX - R * COS30, cy - R / 2);
    poly_add(p, CX + R * COS30, cy - R / 2);
    poly_done(p);
}

/* ---------- the bake ---------- */
static uint16_t *b_lit;    /* the static frame, native RGB565 */
static uint8_t *b_zone;    /* per-pixel zone id */
static int b_ok;

typedef struct {
    poly_t p;
    float cx, cy, br;  /* the bounding circle */
    float core;        /* the depth at which the window reaches its brightest colour */
    bool arc;          /* a stripe: a capsule bent along a circle around the glass centre */
    float a0, a1;      /* the stripe's arc: angles from the top, clockwise */
} win_t;
typedef struct {
    float ax, ay, bx, by, hw;   /* the body */
    float kax, kay, kbx, kby;   /* the dark cap: a capsule along this piece */
    float hx[2], hy[2]; int nh; /* light edges: the body shifted by this much */
    float col[3], cx, cy, br;
} bar_t;

static win_t b_win[WINS];
static bar_t b_bar[3];
static poly_t b_pl1, b_pl2, b_ring, b_ringc, b_core;
static float b_ox[5], b_oy[5];      /* the plasma outline: top-left, top-right, right join, apex, left join */
static float b_lamp[12][2], b_pad[3][5]; /* lamp centres; the core's two ears and its tab */
static float b_ro, b_ringcy;

static inline uint16_t to565(float r, float g, float b)
{
    int R = (int)(r + 4) >> 3, G = (int)(g + 2) >> 2, B = (int)(b + 4) >> 3;
    return (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
}

static inline float plasma_sdf(float x, float y) /* the outline: a trapezoid on a triangle; < 0 inside */
{
    bool in = poly_sdf(&b_pl1, x, y) < 0 || poly_sdf(&b_pl2, x, y) < 0;
    float best = 1e9f;
    for (int k = 0; k < 5; k++) {
        int m = (k + 1) % 5;
        float ex = b_ox[m] - b_ox[k], ey = b_oy[m] - b_oy[k], qx = x - b_ox[k], qy = y - b_oy[k];
        float t = (qx * ex + qy * ey) / (ex * ex + ey * ey);
        t = clamp01(t);
        float dx = qx - ex * t, dy = qy - ey * t, d2 = dx * dx + dy * dy;
        if (d2 < best) best = d2;
    }
    float d = sqrt_fast(best);
    return in ? -d : d;
}

static inline void lamp_col(float t, float *a, float *c) /* the lamp gradient: white core into cyan */
{
    const float *from, *to;
    float u;
    if (t < 0.42f) {
        u = t / 0.42f, *a = 0.97f - 0.09f * u, from = LAMP0, to = LAMP1;
    } else if (t < 0.72f) {
        u = (t - 0.42f) / 0.30f, *a = 0.88f - 0.38f * u, from = LAMP1, to = LAMP2;
    } else {
        u = (t - 0.72f) / 0.28f, *a = 0.5f * (1 - u), from = LAMP2, to = LAMP_END;
    }
    for (int i = 0; i < 3; i++) c[i] = from[i] + (to[i] - from[i]) * u;
}

static inline void bar_draw(const bar_t *b, float x, float y, float *c, uint8_t *z)
{
    float ex = x - b->cx, ey = y - b->cy;
    if (ex * ex + ey * ey > b->br * b->br) return;
    float d = seg_sdf(x, y, b->ax, b->ay, b->bx, b->by, b->hw);
    float dk = seg_sdf(x, y, b->kax, b->kay, b->kbx, b->kby, b->hw);
    float dm = d < dk ? d : dk;
    if (dm >= 0.5f) return;
    float cov = clamp01(0.5f - dm);
    float bc[3] = {b->col[0], b->col[1], b->col[2]};
    for (int h = 0; h < b->nh; h++)
        if (seg_sdf(x, y, b->ax + b->hx[h], b->ay + b->hy[h], b->bx + b->hx[h], b->by + b->hy[h], 0.8f) < 0.5f)
            mix3(bc, BAR_EDGE, 0.55f);
    bool cap = dk < 0.5f;
    if (cap) bc[0] = 5, bc[1] = 44, bc[2] = 120;
    mix3(c, bc, cov);
    if (cov > 0.5f) *z = cap ? RZ_CAP : RZ_SPOKE;
}

#define WIN_ARC_R 187.0f /* the stripes' radius and half-width */
#define WIN_ARC_HW 24.0f

static inline float arc_sdf(const win_t *w, float x, float y) /* < 0 inside the stripe */
{
    float dx = x - CX, dy = y - CY;
    float a = atan2f(dx, -dy) * 57.29578f;
    a = a < w->a0 ? w->a0 : a > w->a1 ? w->a1 : a;
    a *= 0.01745329f;
    float ex = dx - WIN_ARC_R * sinf(a), ey = dy + WIN_ARC_R * cosf(a);
    return sqrt_fast(ex * ex + ey * ey) - WIN_ARC_HW;
}

static uint8_t *b_emit, *b_tmp;

static void bake_rows(void *ctx, int y0, int y1) /* the SDF pass, rows y0..y1-1 */
{
    (void)ctx;
    const float R1 = R_HOUSE + 1.5f, R1sq = R1 * R1, LR2 = LAMP_RAD * LAMP_RAD;
    for (int y = y0; y < y1; y++) {
        float fy = y + 0.5f, dy = fy - CY;
        if (fabsf(dy) > R1) continue;
        for (int x = 0; x < SCR; x++) {
            float fx = x + 0.5f, dx = fx - CX, d2 = dx * dx + dy * dy;
            if (d2 > R1sq) continue;
            float col[3] = {0, 0, 0}, emit = 0;
            uint8_t z = RZ_BG;

            /* 0. the rim of the glass */
            float rim = clamp01(0.8f - fabsf(sqrt_fast(d2) - 228));
            if (rim > 0) col[0] = 13 * rim, col[1] = 26 * rim, col[2] = 38 * rim, z = RZ_FRAME;

            float dp = plasma_sdf(fx, fy);

            /* 1. the windows: bright at heart, paler toward the rim; the bars go over them where they overlap */
            for (int k = 0; k < WINS; k++) {
                const win_t *w = &b_win[k];
                float ex = fx - w->cx, ey = fy - w->cy;
                if (ex * ex + ey * ey > w->br * w->br) continue;
                float d = w->arc ? arc_sdf(w, fx, fy) : poly_sdf(&w->p, fx, fy);
                if (d >= 0.5f) continue;
                float cov = clamp01(0.5f - d), u = clamp01(-d / w->core / 0.7f);
                float wc[3];
                for (int c = 0; c < 3; c++) wc[c] = WIN_EDGE[c] + (WIN_CORE[c] - WIN_EDGE[c]) * u;
                mix3(col, wc, cov);
                if (cov > 0.5f) z = RZ_WIN0 + k;
                if (d < 0) emit = 1;
            }

            /* 2. the black bars: everything up to FRAME_W outside the outline, a hairline on their outer edge */
            if (dp > -0.5f && dp < FRAME_W + 3) {
                float hl = clamp01(0.8f - fabsf(dp - FRAME_W - 0.75f)) * 0.45f;
                col[0] = 12 * hl, col[1] = 52 * hl, col[2] = 80 * hl;
                z = hl > 0.2f ? RZ_FRAME : RZ_BG;
            }

            /* 3. the plasma */
            if (dp < 0.5f) {
                float cov = clamp01(0.5f - dp), din = -dp;
                float t = clamp01((fy - Y_TOP) / 361); /* the tip of the triangle */
                float pc[3] = {0, (216 - 24 * t) * RB_PS, 255 - 7 * t};
                mix3(pc, SHADOW, 0.30f * (1 - sstep(0, 30, din))); /* darker along the bars */
                float dr = poly_sdf(&b_ring, fx, fy);
                if (dr > 0) mix3(pc, HALO, 0.30f * (1 - sstep(0, 32, dr)));
                z = RZ_PLASMA;

                for (int k = 0; k < 12; k++) { /* the lamps: four along each side of the frame */
                    float lx = fx - b_lamp[k][0], ly = fy - b_lamp[k][1], ld2 = lx * lx + ly * ly;
                    if (ld2 >= LR2) continue;
                    float lt = sqrt_fast(ld2) / LAMP_RAD, lc[3], a;
                    lamp_col(lt, &a, lc);
                    mix3(pc, lc, a);
                    if (lt < 0.6f) z = RZ_LAMP;
                }

                for (int k = 0; k < 3; k++) bar_draw(&b_bar[k], fx, fy, pc, &z);

                if (dr < 0.5f) { /* the blue frame, dark along its middle, a light outer edge */
                    float rc = clamp01(0.5f - dr), ad = fabsf(dr);
                    float rt = clamp01((fy - b_ringcy + b_ro / 2) / (1.5f * b_ro));
                    float rc3[3];
                    for (int c = 0; c < 3; c++) rc3[c] = RING_TOP[c] + (RING_BOT[c] - RING_TOP[c]) * rt;
                    float adk = fabsf(poly_sdf(&b_ringc, fx, fy));
                    if (adk < 5.5f) mix3(rc3, RING_DARK, 0.6f * clamp01(4.5f - adk));
                    if (ad < 1.3f) mix3(rc3, RING_HI, 0.45f * clamp01(0.8f - ad));
                    mix3(pc, rc3, rc);
                    if (rc > 0.5f) z = RZ_RING;
                }

                float dc = poly_sdf(&b_core, fx, fy);
                if (dc > 0) { /* the core's glow over the frame */
                    float g = clamp01(1 - dc / 27);
                    mix3(pc, CORE_GLOW, 0.8f * RB_K * g * g);
                }
                for (int k = 0; k < 3; k++) { /* the ears and the tab extend the core */
                    float dd = rbox(fx - b_pad[k][0], fy - b_pad[k][1], b_pad[k][2], b_pad[k][3], b_pad[k][4]);
                    if (dd < dc) dc = dd;
                }
                if (dc < 0.5f) {
                    float cc = clamp01(0.5f - dc);
                    mix3(pc, CORE_WHITE, cc);
                    if (cc > 0.5f) z = RZ_CORE;
                }
                col[0] = pc[0] * cov, col[1] = pc[1] * cov, col[2] = pc[2] * cov;
            }

            int i = y * SCR + x;
            b_lit[i] = to565(col[0], col[1], col[2]);
            b_zone[i] = z;
            b_emit[i] = (uint8_t)mn(255, emit * 255);
        }
    }
}

/* separable box blur over the whole SCRxSCR u8 buffer; window taps through the reciprocal trick */
static void blur_h(const uint8_t *src, uint8_t *dst, int r)
{
    uint32_t recip = (uint32_t)(65536.0f / (2 * r + 1) + 0.5f);
    for (int y = 0; y < SCR; y++) {
        const uint8_t *row = src + y * SCR;
        uint32_t acc = 0;
        for (int x = -r; x <= r; x++) acc += row[x < 0 ? 0 : x > SCR - 1 ? SCR - 1 : x];
        for (int x = 0; x < SCR; x++) {
            dst[y * SCR + x] = (uint8_t)((acc * recip) >> 16);
            acc += row[x + r + 1 > SCR - 1 ? SCR - 1 : x + r + 1] - row[x - r < 0 ? 0 : x - r];
        }
    }
}
static void blur_v(const uint8_t *src, uint8_t *dst, int r)
{
    uint32_t recip = (uint32_t)(65536.0f / (2 * r + 1) + 0.5f);
    for (int x = 0; x < SCR; x++) {
        uint32_t acc = 0;
        for (int y = -r; y <= r; y++) acc += src[(y < 0 ? 0 : y > SCR - 1 ? SCR - 1 : y) * SCR + x];
        for (int y = 0; y < SCR; y++) {
            dst[y * SCR + x] = (uint8_t)((acc * recip) >> 16);
            acc += src[(y + r + 1 > SCR - 1 ? SCR - 1 : y + r + 1) * SCR + x] - src[(y - r < 0 ? 0 : y - r) * SCR + x];
        }
    }
}

static void win_poly(int k, float core, float r, int n, const float *pt)
{
    win_t *w = &b_win[k];
    w->arc = false, w->core = core;
    poly_start(&w->p, r);
    for (int i = 0; i < n; i++) poly_add(&w->p, pt[2 * i], pt[2 * i + 1]);
    poly_done(&w->p);
    w->cx = w->p.cx, w->cy = w->p.cy, w->br = w->p.br;
}
static void win_arc(int k, float a0, float a1)
{
    win_t *w = &b_win[k];
    float am = (a0 + a1) * 0.5f * 0.01745329f;
    w->arc = true, w->a0 = a0, w->a1 = a1, w->core = WIN_ARC_HW * 0.7f;
    w->cx = CX + WIN_ARC_R * sinf(am), w->cy = CY - WIN_ARC_R * cosf(am);
    w->br = WIN_ARC_R * sinf((a1 - a0) * 0.5f * 0.01745329f) + WIN_ARC_HW + 2.5f;
}
static void bar_box(bar_t *b) /* bounding circle over the body and the cap */
{
    float x0 = mn(mn(b->ax, b->bx), mn(b->kax, b->kbx)), x1 = mx(mx(b->ax, b->bx), mx(b->kax, b->kbx));
    float y0 = mn(mn(b->ay, b->by), mn(b->kay, b->kby)), y1 = mx(mx(b->ay, b->by), mx(b->kay, b->kby));
    b->cx = (x0 + x1) / 2, b->cy = (y0 + y1) / 2;
    b->br = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) / 2 + b->hw + 1.5f;
}

void reactor_bake(void)
{
    if (b_ok) return;
    size_t n = (size_t)SCR * SCR;
    b_lit = malloc(n * 2);
    b_zone = malloc(n);
    b_emit = malloc(n);
    b_tmp = malloc(n);
    if (!b_lit || !b_zone || !b_emit || !b_tmp) {
        free(b_emit), free(b_tmp), b_emit = b_tmp = NULL;
        return; /* the screen stays black rather than crashing */
    }
    memset(b_lit, 0, n * 2);
    memset(b_zone, 0, n);
    memset(b_emit, 0, n);

    /* --- the tables --- */
    float ky = CY - 1, hw = RHO / COS30, k = TAN30;
    float xj = CX - hw + k * (Y_JOIN - CY), xs = CX - X_CORNER;
    float ox[5] = {xs, CX + X_CORNER, 2 * CX - xj, CX, xj}, oy[5] = {Y_TOP, Y_TOP, Y_JOIN, CY + 2 * RHO, Y_JOIN};
    memcpy(b_ox, ox, sizeof ox), memcpy(b_oy, oy, sizeof oy);
    poly_start(&b_pl1, 0); /* the top: cut by the bar, steep corners */
    poly_add(&b_pl1, ox[0], oy[0]), poly_add(&b_pl1, ox[1], oy[1]), poly_add(&b_pl1, ox[2], oy[2]), poly_add(&b_pl1, ox[4], oy[4]);
    poly_done(&b_pl1);
    poly_start(&b_pl2, 0); /* the triangle down to the tip */
    poly_add(&b_pl2, ox[4], oy[4]), poly_add(&b_pl2, ox[2], oy[2]), poly_add(&b_pl2, ox[3], oy[3]);
    poly_done(&b_pl2);

    b_ro = CORE_R + 2 * RING_W, b_ringcy = ky - RING_W * 0.4f;
    tri(&b_ring, b_ringcy, b_ro, RING_R);
    tri(&b_ringc, b_ringcy, b_ro - 2 * RING_R, 0); /* the frame's middle line */
    tri(&b_core, ky, CORE_R, 4);
    float pad[3][5] = {{CX - CORE_R * COS30 + 7, ky - CORE_R / 2 + 3, 12, 12, 7},
                       {CX + CORE_R * COS30 - 7, ky - CORE_R / 2 + 3, 12, 12, 7},
                       {CX, ky + CORE_R - 3, 13, 9, 6}};
    memcpy(b_pad, pad, sizeof pad);

    float lx = 2 * LAMP_IN * COS30, lc[3][2] = {{CX - lx, ky - LAMP_IN}, {CX + lx, ky - LAMP_IN}, {CX, ky + 2 * LAMP_IN}};
    const float fr[4] = {0.2073f, 0.4048f, 0.6022f, 0.7997f};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            const float *a = lc[i], *b = lc[(i + 1) % 3];
            b_lamp[i * 4 + j][0] = a[0] + (b[0] - a[0]) * fr[j];
            b_lamp[i * 4 + j][1] = a[1] + (b[1] - a[1]) * fr[j];
        }

    /* the windows, in chase order: top centre, then clockwise from the upper right one */
    float yb = Y_TOP - FRAME_W, g = 2 * CX, yj = CY + 5;
    float ta = CX - sqrtf(226 * 226 - 57 * 57), tb = CX - sqrtf(226 * 226 - 100);
    float tc = CX - hw + k * (yj - CY) - FRAME_W / COS30 - 4;
    float q[36] = {CX - 35, yb, CX + 35, yb, CX + 48, 15, CX - 47, 15,
                   CX + 57, yb, CX + 145, yb, CX + 101, 31, CX + 62, 17,
                   g - ta, CY - 57, g - tb, yj, g - tc, yj,
                   ta, CY - 57, tb, yj, tc, yj,
                   CX - 145, yb, CX - 57, yb, CX - 62, 17, CX - 101, 31};
    win_poly(0, 20, 12, 4, q), win_poly(1, 18, 12, 4, q + 8), win_poly(2, 9, 8, 3, q + 16);
    win_arc(3, 105.6f, 126.35f), win_arc(6, -126.35f, -105.6f);
    win_poly(7, 9, 8, 3, q + 22), win_poly(8, 18, 12, 4, q + 28);
    for (int s = 0; s < 2; s++) { /* the two wedges beside the tip: they taper toward it and run parallel to the bar */
        float spt[20], sgn = s ? 1 : -1;
        for (int i = 0; i < 8; i++) {
            float a = (140.3f + 20.7f * i / 7) * 0.01745329f, sn = sinf(a), c = cosf(a);
            spt[2 * i] = CX + sgn * sn * 212, spt[2 * i + 1] = CY - c * 212; /* the glass side, an arc */
        }
        for (int i = 0; i < 2; i++) { /* then back along a line parallel to the bar; collinear points would break the rounding */
            float a = (161 - 20.7f * i) * 0.01745329f, sn = sinf(a), c = cosf(a), ri = 154.5f / cosf(a - 2.0943951f);
            spt[16 + 2 * i] = CX + sgn * sn * ri, spt[17 + 2 * i] = CY - c * ri;
        }
        win_poly(s ? 4 : 5, 20, 6, 10, spt);
    }

    /* the two spokes up to the frame's corners, and the stem down to the tip */
    for (int s = 0; s < 2; s++) {
        float sgn = s ? 1 : -1, cxr = CX + sgn * b_ro * COS30, cyr = b_ringcy - b_ro / 2;
        float tx = CX + sgn * X_CORNER, l = sqrtf((tx - cxr) * (tx - cxr) + (Y_TOP - cyr) * (Y_TOP - cyr));
        float ux = (tx - cxr) / l, uy = (Y_TOP - cyr) / l, nx = uy * sgn, ny = -fabsf(ux), o = SPOKE_HW - 1.6f;
        bar_t *b = &b_bar[s];
        *b = (bar_t){.ax = cxr - ux * 12, .ay = cyr - uy * 12, .bx = tx - ux * 16, .by = Y_TOP - uy * 16,
                     .hw = SPOKE_HW, .kax = tx - ux * 52, .kay = Y_TOP - uy * 52, .kbx = tx - ux * 27, .kby = Y_TOP - uy * 27,
                     .hx = {nx * o}, .hy = {ny * o}, .nh = 1, .col = {15, 120, 204}};
        bar_box(b);
    }
    b_bar[2] = (bar_t){.ax = CX, .ay = b_ringcy + b_ro - 10, .bx = CX, .by = CY + 231, .hw = SPOKE_HW - 0.5f,
                       .kax = CX, .kay = CY + 162, .kbx = CX, .kby = CY + 182,
                       .hx = {-(SPOKE_HW - 1.6f), SPOKE_HW - 1.6f}, .hy = {0, 0}, .nh = 2, .col = {11, 98, 188}};
    bar_box(&b_bar[2]);

    if (reactor_parallel) reactor_parallel(bake_rows, NULL, 0, SCR);
    else bake_rows(NULL, 0, SCR);

    /* the bloom: the emission softened once (a tight halo, so the black spokes between the windows stay black)
       and added over everything */
    blur_h(b_emit, b_tmp, 10);
    blur_v(b_tmp, b_emit, 10);
    for (int i = 0; i < (int)n; i++) { /* only the windows emit, and only the housing receives: the lit zones keep their colours */
        uint8_t g = b_emit[i];
        if (g < 3 || b_zone[i]) continue; /* only the black housing and bars receive it */
        float gf = g * (1.0f / 255) * RB_K * 0.7f;
        uint16_t c = b_lit[i];
        float r = (c >> 11) * 8.22581f + gf * GLOW[0];
        float gg = ((c >> 5) & 63) * 4.04762f + gf * GLOW[1];
        float b = (c & 31) * 8.22581f + gf * GLOW[2];
        b_lit[i] = to565(r, gg, b);
        b_zone[i] = RZ_GLOW;
    }
    free(b_emit), free(b_tmp);
    b_emit = b_tmp = NULL;
    b_ok = 1;
}

/* ---------- the frame: the baked frame scaled by zone levels, plus the overlays ---------- */

void reactor_lut(const reactor_t *r, uint8_t out[RZ_ZONES])
{
    out[RZ_BG] = 0;
    for (int z = 1; z < RZ_ZONES; z++) {
        float v = r->level[z] * 255;
        out[z] = v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v;
    }
}

/* ordered dithering to hide RGB565 banding in the pulse: a dither unit per one 5-bit quantum */
static const int8_t bayer4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

typedef struct {
    const uint16_t *lit;
    const uint8_t *zone, *lut;
    uint16_t *buf;
    reactor_rect_t box;
    uint8_t swapped;
} draw_t;

static void scale_rows(void *ctx, int y0, int y1)
{
    const draw_t *d = ctx;
    for (int y = y0; y < y1; y++) {
        if (y < d->box.y1 || y > d->box.y2) continue;
        const uint8_t *zone = d->zone + (size_t)y * SCR;
        const uint16_t *lit = d->lit + (size_t)y * SCR;
        uint16_t *dst = d->buf + (size_t)y * SCR;
        const int8_t *by = bayer4 + (y & 3) * 4;
        for (int x = d->box.x1; x <= d->box.x2; x++) {
            uint8_t lv = d->lut[zone[x]];
            uint16_t c = lit[x];
            int dd = by[x & 3] - 8; /* -8..+7: one dither unit is one 5-bit step */
            int R = (((c >> 11) & 31) * lv + 128 + dd) >> 8;
            int G = (((c >> 5) & 63) * lv + 128 + dd) >> 8;
            int B = ((c & 31) * lv + 128 + dd) >> 8;
            if (R < 0) R = 0;
            if (G < 0) G = 0;
            if (B < 0) B = 0;
            uint16_t o = (uint16_t)(R << 11 | G << 5 | B);
            dst[x] = d->swapped ? (uint16_t)(o << 8 | o >> 8) : o;
        }
    }
}

/* additive tint over the scaled frame: dst lerp toward (r,g,b) by a, 0..1 */
static inline void glow_px(uint16_t *buf, int i, float a, float r, float g, float b, bool sw)
{
    uint16_t c = buf[i];
    if (sw) c = (uint16_t)(c << 8 | c >> 8);
    float R = (c >> 11) * 8.22581f, G = ((c >> 5) & 63) * 4.04762f, B = (c & 31) * 8.22581f;
    R += (r - R) * a, G += (g - G) * a, B += (b - B) * a;
    uint16_t o = to565(R, G, B);
    buf[i] = sw ? (uint16_t)(o << 8 | o >> 8) : o;
}

static void overlays(reactor_t *r, uint16_t *buf, int w)
{
    bool sw = r->swapped;
    if (r->flare > 0) { /* the core flash: a compact, white, fading disc */
        float R = 38 + r->flare * 30, fade = clamp01(1 - r->flare) * 0.85f;
        int y1 = (int)mx(0, CY - R - 2), y2 = (int)mn(SCR - 1, CY + R + 2);
        for (int y = y1; y <= y2; y++) {
            float dy = y + 0.5f - CY;
            for (int x = (int)mx(0, CX - R - 2); x <= (int)mn(SCR - 1, CX + R + 2); x++) {
                float d = sqrt_fast((x + 0.5f - CX) * (x + 0.5f - CX) + dy * dy) - R;
                if (d < 1.5f) glow_px(buf, y * w + x, clamp01(0.5f - d * 0.5f) * fade, 255, 255, 255, sw);
            }
        }
    }
    if (r->wave > 0) { /* the shockwave: a thin bright ring running out to the housing */
        float R = 58 + r->wave * 190, fade = powf(1 - r->wave, 1.4f) * 0.85f;
        if (fade > 0.02f) {
            int y1 = (int)mx(0, CY - R - 10), y2 = (int)mn(SCR - 1, CY + R + 10);
            for (int y = y1; y <= y2; y++) {
                float dy = y + 0.5f - CY, dy2 = dy * dy;
                if (dy > R + 9 || -dy > R + 9) continue;
                float out2 = (R + 9) * (R + 9) - dy2;
                if (out2 <= 0) continue;
                int xs = (int)(CX - sqrt_fast(out2)), xe = (int)(CX + sqrt_fast(out2));
                if (xs < 0) xs = 0;
                if (xe > SCR - 1) xe = SCR - 1;
                for (int x = xs; x <= xe; x++) {
                    float d = fabsf(sqrt_fast((x + 0.5f - CX) * (x + 0.5f - CX) + dy2) - R) - 6;
                    if (d < 1.5f) glow_px(buf, y * w + x, clamp01(0.5f - d * 0.4f) * fade, 205, 240, 255, sw);
                }
            }
        }
    }
}

void (*reactor_start)(reactor_t *r, uint16_t *buf, int w, int h);
volatile int reactor_busy;
void (*reactor_parallel)(void (*job)(void *ctx, int y0, int y1), void *ctx, int y0, int y1);

reactor_rect_t reactor_draw(reactor_t *r, uint16_t *buf, int w, int h)
{
    (void)w;
    reactor_rect_t none = {0, 0, -1, -1};
    if (!b_ok) return none;
    int pad = (int)(R_HOUSE + 2);
    reactor_rect_t box = {CX - pad, CY - pad, CX + pad, CY + pad};
    if (box.x1 < 0) box.x1 = 0;
    if (box.y1 < 0) box.y1 = 0;
    if (box.x2 > SCR - 1) box.x2 = SCR - 1;
    if (box.y2 > SCR - 1) box.y2 = SCR - 1;
    uint8_t lut[RZ_ZONES];
    reactor_lut(r, lut);
    draw_t dd = {b_lit, b_zone, lut, buf, box, r->swapped};
    if (reactor_parallel) reactor_parallel(scale_rows, &dd, box.y1, box.y2 + 1);
    else scale_rows(&dd, box.y1, box.y2 + 1);
    overlays(r, buf, SCR);
    r->drawn = box;
    return box;
}
