/* The arc reactor character screen: the heartbeat pulse, the wake ignition, the tap surge,
   and Pip's power management (dim, sleep, wake on touch or lift). The look itself is
   ui/reactor.c; this file is the life around it. */
#include "heart.h"
#include "imu.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define SCR 466
#define TAP_MS 300
#define HB_T 0.95f          /* one heartbeat, s (about 63 bpm) */
#define SURGE_S 0.70f       /* a tap's flash: this long */
#define FLARE_S 0.55f       /* the core flare */
#define WAVE_S 0.80f        /* the shockwave out to the housing */
#define INTRO_S 2.35f       /* the ignition sequence after power-on */
#define DIM_TO 0.24f        /* the screen about to sleep: this share of the light */
#define ECO_FRAME_MS 50     /* energy saving: at most 20 frames a second */
#define FRAME_MS 33         /* otherwise 30 is plenty for a pulse */

static struct {
    lv_obj_t *canvas, *status;
    lv_draw_buf_t *buf, *back;    /* back: a second canvas when the frame renders in the background */
    reactor_t rface;              /* the frame being drawn in the background: a snapshot of r */
    bool pending;
    uint32_t last_tick, last_swap, last_draw;
    uint8_t back_lut[RZ_ZONES];   /* what the back canvas last shows (frames with nothing new are skipped) */
    reactor_t r;
    imu_t imu;
    float t;                      /* the heart's own clock, s */
    float up;                     /* uptime, s */
    /* the surge: a flash of power (a tap, a win, the timer) */
    float surge_left, flare_t, wave_t; /* flare_t/wave_t run from 0; < 0 = not running */
    float flicker_left;           /* shaken: unstable for a moment */
    bool intro_surge;            /* the ignition's own flare, once */
    float intro;                 /* >= 0: seconds into the ignition; < 0 done */
    /* power, as Pip had it */
    struct { int after; float idle, lp[3], g[3]; bool dozed, dim, hold; } pw;
    float dark_in;                /* > 0: the screen goes dark in this many seconds (face down) */
    bool dark;
    bool eco, no_shakes, bat_charging;
    int bat_pct;
    float status_left;            /* the status plate's own countdown */
    /* touch */
    float sx, sy, fx, fy, path;
    uint32_t press_tick;
    void (*on_swipe)(int dir);
    float frame_ms;               /* draw time, smoothed, for the log */
} s = {.bat_pct = -1, .intro = -1, .flare_t = -1, .wave_t = -1, .pw = {.after = 30}};

/* ---------- the heartbeat ---------- */

static float heartbeat(float t) /* a strong beat, a softer one, then rest */
{
    float p = fmodf(t, HB_T);
    if (p < 0) p += HB_T;
    if (p < 0.05f) return p / 0.05f;
    if (p < 0.20f) return 1 - (p - 0.05f) / 0.15f * 0.55f;
    if (p < 0.26f) return 0.45f + (p - 0.20f) / 0.06f * 0.35f;
    if (p < 0.55f) return 0.80f - (p - 0.26f) / 0.29f * 0.45f;
    return 0.35f;
}

/* the windows chase: each one peaks a little after the last, once a heartbeat */
static void levels_fill(float *lv, float t)
{
    float hb = heartbeat(t);
    lv[RZ_FRAME] = 0.90f + hb * 0.10f;
    lv[RZ_RING] = 0.82f + hb * 0.18f;
    lv[RZ_SPOKE] = 0.82f + hb * 0.18f;
    lv[RZ_CAP] = 0.86f + hb * 0.14f;
    lv[RZ_PLASMA] = 0.34f + hb * 0.60f;
    lv[RZ_LAMP] = 0.45f + heartbeat(t - 0.03f) * 0.65f;
    lv[RZ_CORE] = 0.38f + heartbeat(t + 0.01f) * 0.80f;
    lv[RZ_GLOW] = 0.36f + hb * 0.62f;
    for (int k = 0; k < RZ_WINS; k++) { /* the windows chase around the housing once a heartbeat */
        float ph = fmodf(t - k * (HB_T / RZ_WINS) + HB_T * 4, HB_T);
        lv[RZ_WIN0 + k] = ph < 0.10f ? 0.66f + sinf(ph / 0.10f * 3.14159f) * 0.34f : 0.66f;
    }
}

/* ignition: how far along a zone's own lighting-up is, with a little overshoot */
static float ignite_gate(float t, float start, float dur)
{
    float u = (t - start) / dur;
    if (u <= 0) return 0;
    if (u >= 1) return 1;
    return u < 0.3f ? 1.3f * u / 0.3f : 1.3f - 0.3f * (u - 0.3f) / 0.7f;
}

/* ---------- the frame: levels for this moment, then draw ---------- */

static void levels_now(float lv[RZ_ZONES])
{
    levels_fill(lv, s.t);
    if (s.intro >= 0) { /* the ignition: each zone lights at its own moment */
        for (int z = 1; z < RZ_ZONES; z++) lv[z] *= 0.9f * ignite_gate(s.intro, 1.9f, 0.45f) + 0.1f;
        for (int k = 0; k < RZ_WINS; k++) lv[RZ_WIN0 + k] *= ignite_gate(s.intro, 0.10f + k * 0.055f, 0.22f);
        lv[RZ_FRAME] *= ignite_gate(s.intro, 0.55f, 0.35f);
        lv[RZ_RING] *= ignite_gate(s.intro, 0.60f, 0.35f);
        lv[RZ_SPOKE] *= ignite_gate(s.intro, 0.60f, 0.35f);
        lv[RZ_CAP] *= ignite_gate(s.intro, 0.60f, 0.35f);
        lv[RZ_PLASMA] *= ignite_gate(s.intro, 0.95f, 0.40f);
        lv[RZ_GLOW] *= ignite_gate(s.intro, 0.95f, 0.50f);
        lv[RZ_LAMP] *= ignite_gate(s.intro, 1.25f, 0.30f);
        lv[RZ_CORE] *= ignite_gate(s.intro, 1.50f, 0.35f);
        if (s.intro >= 1.85f && !s.intro_surge) { /* the core catches: a flash and a shockwave */
            s.intro_surge = true;
            s.surge_left = SURGE_S, s.flare_t = 0, s.wave_t = 0;
        }
    }
    if (s.surge_left > 0) { /* a flash of power over everything */
        float k = s.surge_left / SURGE_S;
        for (int z = 1; z < RZ_ZONES; z++) lv[z] = fminf(1.35f, lv[z] + k * 0.55f);
    }
    if (s.flicker_left > 0) { /* shaken: the light stutters */
        float j = (float)lv_rand(0, 255) / 255.0f * 0.30f - 0.15f;
        for (int z = 1; z < RZ_ZONES; z++) lv[z] = fmaxf(0, fminf(1.35f, lv[z] + j));
    }
    if (s.pw.dim)
        for (int z = 1; z < RZ_ZONES; z++) lv[z] *= DIM_TO;
}

static void surge(float strength)
{
    if (s.dark) return;
    s.surge_left = SURGE_S * fminf(1.3f, strength);
    s.flare_t = 0;
    s.wave_t = 0;
}

/* ---------- power, as Pip had it: dim, sleep, wake ---------- */

#define DARK_AFTER_S 1.0f   /* face down: the screen goes dark this long after */
#define DARK_AGAIN_S 5.0f
#define DIM_BEFORE_S 5.0f

static void light_up(void)
{
    s.pw.idle = 0, s.pw.dozed = s.pw.dim = false;
    s.dark = false;
    s.dark_in = s.imu.face_down ? DARK_AGAIN_S : 0;
}

void heart_seen(void) { light_up(); }
void heart_wake(void) { light_up(); }

int heart_display_level(void) { return s.dark ? 0 : s.pw.dim ? 25 : 100; }
bool heart_display_on(void) { return !s.dark; }
void heart_power(int seconds) { s.pw.after = seconds < 0 ? 0 : seconds, s.pw.idle = 0; }
int heart_power_after(void) { return s.pw.after; }
void heart_hold_awake(bool on) { s.pw.hold = on; }
void heart_eco(bool on) { s.eco = on; }
bool heart_eco_on(void) { return s.eco; }
bool heart_mic_wanted(void) { return false; } /* the heart does not listen; the noise meter asks for itself */
void heart_shake_ok(bool ok) { s.no_shakes = !ok; }
void heart_battery(int pct, bool charging)
{
    if (charging && !s.bat_charging && !s.dark) surge(0.7f); /* plugged in: a pulse of power */
    s.bat_pct = pct, s.bat_charging = charging;
}
void heart_game(int result) /* the games tell the heart how it went */
{
    if (result == HEART_GAME_WON) surge(1.0f);
    else if (result == HEART_GAME_LOST) s.flicker_left = 0.6f;
    else surge(1.2f);
}
void heart_alarm(void) { light_up(); surge(1.3f); } /* the timer rang */
void heart_wake_up(void) { s.intro = 0, s.intro_surge = false, voice_say(VOICE_POWER_ON); }
float heart_frame_ms(void) { return s.frame_ms; }
int heart_steps(void) { return s.imu.steps; }

static void power(float dt)
{
    if (lv_display_get_inactive_time(NULL) < 300) { /* a finger on the glass */
        if (s.pw.dozed) light_up();
        s.pw.idle = 0;
    }
    s.pw.idle += dt;
    if (s.pw.hold) s.pw.idle = 0;
    if (s.dark || s.pw.after <= 0) { s.pw.dim = false; return; }
    s.pw.dim = s.pw.idle > s.pw.after - fminf(DIM_BEFORE_S, s.pw.after * 0.5f);
    if (s.pw.idle > s.pw.after) {
        s.dark = true, s.pw.dozed = true, s.pw.dim = false;
        memcpy(s.pw.g, s.pw.lp, sizeof s.pw.g); /* how it lay when it dozed off */
        voice_say(VOICE_POWER_OFF);
    }
}

void heart_imu(float ax, float ay, float az, float dt)
{
    int ev = imu_feed(&s.imu, ax, ay, az, dt);
    /* picked up? smoothed gravity against how it lay when it dozed off */
    float k = fminf(1, dt * 5);
    s.pw.lp[0] += (ax - s.pw.lp[0]) * k, s.pw.lp[1] += (ay - s.pw.lp[1]) * k, s.pw.lp[2] += (az - s.pw.lp[2]) * k;
    if (s.imu.energy > 0.35f) s.pw.idle = 0; /* handled, not just carried */
    if (s.pw.dozed) {
        float d = s.pw.lp[0] * s.pw.g[0] + s.pw.lp[1] * s.pw.g[1] + s.pw.lp[2] * s.pw.g[2];
        float n = sqrtf((s.pw.lp[0] * s.pw.lp[0] + s.pw.lp[1] * s.pw.lp[1] + s.pw.lp[2] * s.pw.lp[2]) *
                       (s.pw.g[0] * s.pw.g[0] + s.pw.g[1] * s.pw.g[1] + s.pw.g[2] * s.pw.g[2]));
        if (n > 0.1f && d / n < 0.906f) light_up(); /* turned more than 25 degrees */
    }
    if (ev & IMU_FACE_DOWN) s.dark_in = DARK_AFTER_S; /* lying face down: off in a second */
    if (ev & IMU_FACE_UP) s.dark = false, s.dark_in = 0;
    if ((ev & IMU_FALL) && !s.dark) surge(0.7f); /* caught: a jolt */
    if ((ev & IMU_SHAKE) && !s.imu.face_down && !s.no_shakes && !s.dark) {
        s.pw.idle = 0;
        s.flicker_left = 0.45f; /* the light stutters */
        voice_say(VOICE_FLICKER);
    }
}

void heart_on_swipe(void (*cb)(int dir)) { s.on_swipe = cb; }

/* ---------- the status plate: the bottom key on the heart ---------- */

void heart_status(void)
{
    if (s.status_left > 0) { /* pressed again: hide it at once */
        s.status_left = 0;
        lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char t[96], bat[12];
    lv_snprintf(bat, sizeof bat, "%s", shell_battery_text());
    int h = (int)(s.up / 3600), m = (int)(s.up / 60) % 60;
    lv_snprintf(t, sizeof t, "заряд %s   аптайм %d:%02d   шаги %d", bat, h, m, s.imu.steps);
    lv_label_set_text(s.status, th_label(t));
    lv_obj_remove_flag(s.status, LV_OBJ_FLAG_HIDDEN);
    s.status_left = 3.5f;
}

/* ---------- the frame loop ---------- */

static void redraw(reactor_rect_t r)
{
    if (r.x2 < r.x1) return;
    lv_area_t a = {r.x1, r.y1, r.x2, r.y2};
    lv_obj_invalidate_area(s.canvas, &a);
}

static void frame_took(uint32_t from)
{
    float ms = (float)lv_tick_elaps(from);
    s.frame_ms += (ms - s.frame_ms) * 0.1f;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(s.last_tick) / 1000.0f, 0.1f);
    s.last_tick = lv_tick_get();
    s.t += dt;
    s.up += dt;

    power(dt);
    if (s.surge_left > 0) s.surge_left -= dt;
    if (s.flare_t >= 0 && (s.flare_t += dt) > FLARE_S) s.flare_t = -1;
    if (s.wave_t >= 0 && (s.wave_t += dt) > WAVE_S) s.wave_t = -1;
    if (s.flicker_left > 0) s.flicker_left -= dt;
    if (s.status_left > 0 && (s.status_left -= dt) <= 0) lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);
    if (s.dark_in > 0 && (s.dark_in -= dt) <= 0 && !s.dark) s.dark = true, voice_say(VOICE_POWER_OFF);
    if (s.intro >= 0 && (s.intro += dt) > INTRO_S) s.intro = -1;

    if (s.dark || lv_obj_get_screen(s.canvas) != lv_screen_active()) { /* asleep, or an app is up: live on, draw nothing */
        s.last_swap = lv_tick_get();
        return;
    }

    float lv[RZ_ZONES];
    levels_now(lv);
    for (int z = 0; z < RZ_ZONES; z++) s.r.level[z] = lv[z];
    s.r.flare = s.flare_t >= 0 ? s.flare_t / FLARE_S : 0;
    s.r.wave = s.wave_t >= 0 ? s.wave_t / WAVE_S : 0;

    /* when to paint: overlays always move; the pulse only when a level actually changed,
       and no more often than the frame cap */
    uint32_t cap = s.eco ? ECO_FRAME_MS : FRAME_MS;
    bool busy_vis = s.flare_t >= 0 || s.wave_t >= 0 || s.intro >= 0;
    if (!busy_vis && lv_tick_elaps(s.last_draw) < cap) return;
    uint8_t lut[RZ_ZONES];
    reactor_lut(&s.r, lut);
    if (!busy_vis && memcmp(lut, s.back_lut, sizeof lut) == 0) return; /* a still moment: keep the frame */
    s.last_draw = lv_tick_get();

    if (reactor_start) { /* the firmware draws the next frame in the background while LVGL shows this one */
        if (reactor_busy) return;
        if (s.pending) {
            uint8_t *d = s.buf->data;
            s.buf->data = s.back->data, s.back->data = d; /* swap the canvases */
            redraw(s.rface.drawn);
            memcpy(s.back_lut, lut, sizeof s.back_lut);
            s.pending = false;
            frame_took(s.last_swap);
            s.last_swap = lv_tick_get();
        }
        s.rface = s.r;
        s.pending = true;
        reactor_start(&s.rface, (uint16_t *)s.back->data, SCR, SCR);
        return;
    }
    uint32_t t0 = lv_tick_get();
    reactor_draw(&s.r, (uint16_t *)s.buf->data, SCR, SCR);
    memcpy(s.back_lut, lut, sizeof s.back_lut);
    redraw(s.r.drawn);
    frame_took(t0);
}

/* ---------- touch: a tap is a surge, a flick opens the menu ---------- */

static void touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        float d = code == LV_EVENT_PRESSED ? 0 : hypotf(p.x - s.fx, p.y - s.fy);
        s.fx = p.x, s.fy = p.y;
        s.path += d;
    }
    if (code == LV_EVENT_PRESSED) {
        heart_seen();
        s.sx = s.fx, s.sy = s.fy;
        s.press_tick = lv_tick_get();
        s.path = 0;
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        float dx = s.fx - s.sx, dy = s.fy - s.sy;
        uint32_t ms = lv_tick_elaps(s.press_tick);
        /* a quick one-way flick is a swipe to the menu; anything else that moved was a stroke */
        bool swipe = ms < 450 && fabsf(dx) > 110 && fabsf(dy) < fabsf(dx) * 0.6f && s.path < fabsf(dx) * 1.4f;
        if (code == LV_EVENT_RELEASED && swipe && s.on_swipe) s.on_swipe(dx < 0 ? -1 : 1);
        else if (code == LV_EVENT_RELEASED && ms < TAP_MS && s.path < 25) { /* a tap: a flash of power, a zap with it */
            surge(1.0f);
            voice_say(VOICE_SURGE);
        }
    }
}

void heart_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_black(), 0);

    reactor_bake(); /* the one-time pass that paints the whole look */

    s.r.swapped = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED;
    lv_color_format_t cf = s.r.swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565;
    s.buf = lv_draw_buf_create(SCR, SCR, cf, 0);
    LV_ASSERT_MALLOC(s.buf);
    lv_draw_buf_clear(s.buf, NULL);
    if (reactor_start) {
        s.back = lv_draw_buf_create(SCR, SCR, cf, 0);
        LV_ASSERT_MALLOC(s.back);
        lv_draw_buf_clear(s.back, NULL);
    }
    s.canvas = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(s.canvas, s.buf);
    lv_obj_add_flag(s.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESS_LOST, NULL);

    /* the status plate the bottom key brings up */
    s.status = lv_label_create(parent);
    lv_obj_set_style_text_font(s.status, th->tiny, 0);
    lv_obj_set_style_text_color(s.status, lv_color_hex(th->dim), 0);
    lv_obj_set_style_text_align(s.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s.status, "");
    lv_obj_align(s.status, LV_ALIGN_TOP_MID, 0, 396);
    lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s.status, LV_OBJ_FLAG_CLICKABLE);

    memset(s.back_lut, 0xFF, sizeof s.back_lut); /* nothing has been drawn yet */
    s.last_tick = s.last_swap = lv_tick_get();
    lv_timer_create(tick_cb, reactor_start ? 4 : 16, NULL);
}
