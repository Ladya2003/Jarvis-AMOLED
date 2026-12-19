/* The arc reactor: procedural renderer, pure C, no LVGL, no platform code.
   The whole look (geometry, shading, baked bloom) is painted ONCE by reactor_bake() into a
   static frame plus a per-pixel zone map; every frame after that is the static frame scaled
   by a brightness level per zone (the heartbeat) plus small surge overlays. The zone map is
   what makes the pulse cheap: a byte per pixel decides which of the 18 animated zones
   (the 9 windows, the plasma, the lamps, the core...) a pixel belongs to. */
#pragma once
#include <stdint.h>

/* zones: what animates together */
enum { RZ_BG = 0,             /* the black housing */
       RZ_WIN0 = 1,          /* the 9 windows, in chase order: top, then clockwise */
       RZ_FRAME = 10,        /* the hairline on the black bars */
       RZ_PLASMA = 11, RZ_LAMP = 12, RZ_RING = 13, RZ_SPOKE = 14, RZ_CAP = 15, RZ_CORE = 16,
       RZ_GLOW = 17,         /* the windows' light spilled onto the housing */
       RZ_ZONES = 18 };
#define RZ_WINS 9

typedef struct { int x1, y1, x2, y2; } reactor_rect_t; /* inclusive; empty when x2 < x1 */

typedef struct {
    float level[RZ_ZONES]; /* brightness per zone, 0..1.35 (clamped); BG is ignored */
    float flare;           /* 0..1: the white core flash (0 = none) */
    float wave;           /* 0..1: the shockwave ring running out (0 = none) */
    uint8_t swapped;       /* buf holds byte-swapped RGB565 (the panel's order) */
    reactor_rect_t drawn;  /* render state: what was painted last frame */
} reactor_t;

void reactor_bake(void);   /* one-time: the static frame + zone map (slow, ~0.2 s) */
reactor_rect_t reactor_draw(reactor_t *r, uint16_t *buf, int w, int h); /* a frame; returns the area */
void reactor_lut(const reactor_t *r, uint8_t out[RZ_ZONES]); /* the quantised levels, to compare frames */

/* Optional (firmware): draw a frame in the background. reactor_start returns at once with
   reactor_busy set; it drops to 0 when the frame is in buf. NULL = draw in place. */
extern void (*reactor_start)(reactor_t *r, uint16_t *buf, int w, int h);
extern volatile int reactor_busy;

/* run job(ctx, y0, y1) over rows split between cores and return when all done; NULL = one core */
extern void (*reactor_parallel)(void (*job)(void *ctx, int y0, int y1), void *ctx, int y0, int y1);
