/* The HUD theme: one look, cyan on black, built from cells on an 11 px pitch (Pip's
   "Диагностика" kit, restyled for the arc reactor). Everything the apps draw comes from
   these helpers, so the whole device changes its skin from here. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

enum { TH_HUD, TH_COUNT };
enum { ICONS_OUTLINE, ICONS_GLASS, ICONS_BLOCKS };

typedef struct {
    const char *name;
    uint32_t bg, text, dim, faint, panel, accent, good, grid; /* grid: dot pattern colour, 0 = none */
    uint32_t mute, off;                       /* third ink, an unlit cell */
    const lv_font_t *small, *body, *digits, *big, *title; /* capitals only, may be NULL */
    const lv_font_t *tiny, *tiny_bold, *button; /* 20 px data rows and headers, semibold buttons */
    bool caps;   /* labels in capitals */
    int radius;  /* buttons and cards */
    int icons;   /* ICONS_*: how app icons are drawn */
} theme_t;

extern const theme_t themes[TH_COUNT];
extern const theme_t *th; /* the current one */
void theme_select(int i);
int theme_index(void);
uint32_t th_mute(void);
uint32_t th_off(void);

/* helpers the apps share */
const char *th_label(const char *text);              /* upper-cased when the theme writes in capitals */
lv_obj_t *th_text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text);
lv_obj_t *th_button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb);
void th_screen(lv_obj_t *scr);                        /* background colour and the dot grid */

/* the cell kit: everything is cells, 9 px on an 11 px pitch */
#define TH_NONE 0xFF000000u /* a cell colour that draws nothing */
typedef struct { int16_t x, y; uint8_t w, h; uint32_t color; } th_cell_t;
lv_obj_t *th_cells(lv_obj_t *parent, th_cell_t *cells, int n); /* one object draws them all; the array outlives it */
void th_cell_set(lv_obj_t *o, th_cell_t *c, uint32_t color);   /* recolour one, redraw just it */
lv_obj_t *th_cursor(lv_obj_t *parent, int w, int h, uint32_t color); /* a blinking block, 500/500 ms */
lv_obj_t *th_header(lv_obj_t *scr, const char *text, int y);       /* "JARVIS // ..." with the cursor and a rule */
lv_obj_t *th_footer(lv_obj_t *scr, const char *text, int y);       /* the button hints */
void th_leader(lv_obj_t *label, const char *key, const char *val, int width); /* KEY ...... value, monospace */
void th_wipe(lv_obj_t *scr, uint32_t bg);                            /* load a screen with a top-down scan, 220 ms */
lv_obj_t *th_box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color); /* a plain filled rectangle */
extern const char *const th_glyph[10][7];                     /* 5x7 digits, rows of '1' */
int th_blocks(th_cell_t *c, int x0, int y0, const char *shape, int pitch, int size); /* cells for "00:00"-like digits */
void th_blocks_show(lv_obj_t *o, th_cell_t *c, const char *s, uint32_t on);
void th_blocks_hide(lv_obj_t *o, th_cell_t *c, int n);
void th_ring(th_cell_t *c, int n, float r, int size);         /* n cells round the centre, clockwise from 12 */
int th_pattern(th_cell_t *c, const char *const *rows, int nrows, int x0, int y0, int pitch, int size, uint32_t color);
lv_obj_t *th_text_at(lv_obj_t *scr, const lv_font_t *font, uint32_t color, const char *text, int x, int y); /* x < 0: centred */
lv_obj_t *th_button_at(lv_obj_t *scr, int x, int y, int w, const char *text, bool primary, lv_event_cb_t cb); /* 44 px high */
lv_obj_t *th_plate(lv_obj_t *scr, int x, int y, int w, int h, const lv_font_t *font, const char *text, bool left, lv_obj_t **label);
