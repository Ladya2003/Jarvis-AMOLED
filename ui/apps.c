/* The menu's apps: Часы, Шумомер, Таймер, Секундомер, Игры. Each one builds its screen in
   open() and cleans its timers in close(); logic and rules come from Pip-KeyPet, the look
   is the HUD skin (cells, block digits, scan-lines). The games live under "Игры". */
#include "doodle.h"
#include "chat.h"
#include "heart.h"
#include "maze.h"
#include "mic.h"
#include "net.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define SCR 466

static struct tm local_now(void)
{
    time_t now = (time_t)shell_local_time();
    struct tm tm;
    gmtime_r(&now, &tm);
    return tm;
}

static const char *const WD[] = {"вс", "пн", "вт", "ср", "чт", "пт", "сб"};
static const char *const MON[] = {"янв", "фев", "мар", "апр", "мая", "июн", "июл", "авг", "сен", "окт", "ноя", "дек"};

/* ================= clock: block digits, a cell a second, and a hand-set time ================= */

static struct {
    lv_obj_t *grid, *date, *rows[2], *foot;
    th_cell_t tc[147 + 60 + 1];
    int nd;
    lv_timer_t *timer;
    bool set;         /* setting the time by hand: drag round the dial, the keys turn the hours */
    int set_min;      /* minute of the day being set */
} ck;

static void clock_show(void)
{
    struct tm tm = local_now();
    int hh, mm;
    if (ck.set) hh = ck.set_min / 60, mm = ck.set_min % 60;
    else hh = tm.tm_hour, mm = tm.tm_min;
    char t[48];
    snprintf(t, sizeof t, "%02d:%02d", hh, mm);
    th_blocks_show(ck.grid, ck.tc, t, ck.set ? th->accent : th->text);
    th_cell_t *k = &ck.tc[ck.nd + 60];
    for (int i = 0; i < 60; i++) /* the second ring: a cell a second; while setting, the dial holds still */
        th_cell_set(ck.grid, &ck.tc[ck.nd + i], !ck.set && i < tm.tm_sec ? th->text : th->off);
    th_cell_set(ck.grid, k, TH_NONE); /* the knob moves: clear it where it was first */
    if (ck.set) { /* the hand on the dial, at the minute being set */
        float a = ck.set_min * 6.2831853f / 1440 - 1.5707963f;
        int kx = (int)lroundf(SCR / 2 + cosf(a) * 214), ky = (int)lroundf(SCR / 2 + sinf(a) * 214);
        k->x = (int16_t)(kx - 12), k->y = (int16_t)(ky - 12), k->w = k->h = 24;
        th_cell_set(ck.grid, k, th->accent);
    }
    snprintf(t, sizeof t, "%s  %d %s %d", WD[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon], tm.tm_year + 1900);
    lv_label_set_text(ck.date, th_label(t));
    snprintf(t, sizeof t, "%d", heart_steps());
    th_leader(ck.rows[0], "шаги", t, 202);
    th_leader(ck.rows[1], "заряд", shell_battery_text(), 202);
    lv_label_set_text(ck.foot, th_label(ck.set ? "крути: мин   кнопки: час"
                                               : "тап: время"));
}

static void clock_tick(lv_timer_t *t)
{
    (void)t;
    if (ck.set) return; /* the dial holds still while it is being set */
    struct tm tm = local_now();
    for (int i = 0; i < 60; i++) th_cell_set(ck.grid, &ck.tc[ck.nd + i], i < tm.tm_sec ? th->text : th->off);
    char d[32];
    snprintf(d, sizeof d, "%s %d %s", WD[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon]);
    lv_label_set_text(ck.date, th_label(d));
}

static int64_t civil_days(int y, int m, int d) /* days from 1970-01-01, no timegm in newlib */
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void clock_save(void)
{
    struct tm tm = local_now();
    int64_t unix = civil_days(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) * 86400 + (int64_t)ck.set_min * 60;
    shell_set_time(unix);
    ck.set = false;
    clock_show();
}

static void clock_drag(lv_event_t *e) /* in set mode: round the dial, four minutes a detent */
{
    (void)e;
    if (!ck.set) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    float dx = p.x - SCR / 2, dy = p.y - SCR / 2;
    if (hypotf(dx, dy) < 140) return; /* the middle is for the buttons */
    float a = atan2f(dx, -dy) * 57.2958f;
    if (a < 0) a += 360;
    ck.set_min = (int)(a * 4) % 1440;
    clock_show();
}

static void clock_tap(lv_event_t *e)
{
    (void)e;
    if (ck.set) clock_save();
    else {
        struct tm tm = local_now();
        ck.set_min = tm.tm_hour * 60 + tm.tm_min;
        ck.set = true;
        clock_show();
    }
}

/* in set mode the side keys turn the hours; out of it they go back as usual */
static bool clock_button(int id)
{
    if (!ck.set) return false;
    ck.set_min = (ck.set_min + (id == HEART_BTN_PWR ? 60 : 1440 - 60)) % 1440;
    clock_show();
    return true;
}

static void clock_open(lv_obj_t *scr)
{
    ck.set = false;
    th_header(scr, "время", 52);
    ck.date = th_text_at(scr, th->tiny, th->dim, "", -1, 125);
    ck.nd = th_blocks(ck.tc, 97, 163, "00:00", 11, 9);
    th_ring(ck.tc + ck.nd, 60, 214, 8);
    ck.tc[ck.nd + 60] = (th_cell_t){0, 0, 24, 24, TH_NONE}; /* the set-mode knob */
    ck.grid = th_cells(scr, ck.tc, ck.nd + 61);
    for (int i = 0; i < 2; i++) ck.rows[i] = th_text_at(scr, th->tiny, th->text, "", 116, 263 + i * 26);
    ck.foot = th_footer(scr, "", 363);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, clock_tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(scr, clock_drag, LV_EVENT_PRESSING, NULL);
    clock_show();
    ck.timer = lv_timer_create(clock_tick, 250, NULL);
}

static void clock_close(void) { lv_timer_delete(ck.timer); }

/* ================= timer: drag the ring to set minutes, it keeps running when you leave ================= */

static struct {
    int minutes;
    bool running, open;
    uint32_t end_tick, left_ms; /* left_ms when paused */
    lv_timer_t *ui;
    lv_obj_t *grid, *head, *sub, *go, *pause, *foot;
    th_cell_t tc[70 + 147 + 60 + 2]; /* "MM" while setting, "MM:SS" while counting, the ring, the knob */
} tm_ = {.minutes = 5};
#define TM_MM 0
#define TM_MMSS 70
#define TM_RING (70 + 147)
#define TM_KNOB (70 + 147 + 60)

static uint32_t timer_left(void)
{
    if (!tm_.running) return tm_.left_ms;
    int32_t left = (int32_t)(tm_.end_tick - lv_tick_get());
    return left > 0 ? (uint32_t)left : 0;
}

static void timer_ui(lv_timer_t *t)
{
    (void)t;
    if (!tm_.open) return;
    uint32_t left = timer_left();
    bool fresh = !tm_.running && left == (uint32_t)tm_.minutes * 60000;
    char t2[32];
    lv_label_set_text(tm_.head, th_label(fresh ? "таймер // готов" : tm_.running ? "таймер // идёт" : "таймер // пауза"));
    if (fresh) {
        snprintf(t2, sizeof t2, "%02d", tm_.minutes);
        th_blocks_hide(tm_.grid, tm_.tc + TM_MMSS, 147);
        th_blocks_show(tm_.grid, tm_.tc + TM_MM, t2, th->text);
        lv_label_set_text(tm_.sub, th_label("минут"));
    } else {
        snprintf(t2, sizeof t2, "%02u:%02u", (unsigned)(left / 60000), (unsigned)(left / 1000 % 60));
        th_blocks_hide(tm_.grid, tm_.tc + TM_MM, 70);
        th_blocks_show(tm_.grid, tm_.tc + TM_MMSS, t2, tm_.running ? th->text : th->dim);
        snprintf(t2, sizeof t2, "из %02d:00", tm_.minutes);
        lv_label_set_text(tm_.sub, th_label(t2));
    }
    /* a cell a minute: set, or still to go; the running minute blinks */
    int lit = fresh ? tm_.minutes : (int)((left + 59999) / 60000);
    bool blink = tm_.running && lv_tick_get() / 500 % 2;
    for (int i = 0; i < 60; i++)
        th_cell_set(tm_.grid, &tm_.tc[TM_RING + i], i < lit - 1 || (i == lit - 1 && !blink) ? th->text : i == lit - 1 ? th->dim : th->off);
    th_cell_t *k = &tm_.tc[TM_KNOB];
    float a = (tm_.minutes - 0.5f) * 6.2831853f / 60 - 1.5707963f;
    int kx = (int)lroundf(SCR / 2 + cosf(a) * 196), ky = (int)lroundf(SCR / 2 + sinf(a) * 196);
    if (k[0].x != kx - 11 || k[0].y != ky - 11 || (k[0].color == TH_NONE) == fresh) {
        k[0] = (th_cell_t){(int16_t)(kx - 11), (int16_t)(ky - 11), 22, 22, fresh ? th->text : TH_NONE};
        k[1] = (th_cell_t){(int16_t)(kx - 4), (int16_t)(ky - 4), 8, 8, fresh ? th->bg : TH_NONE};
        lv_obj_invalidate(tm_.grid);
    }
    lv_obj_set_flag(tm_.go, LV_OBJ_FLAG_HIDDEN, tm_.running);
    lv_obj_set_flag(tm_.pause, LV_OBJ_FLAG_HIDDEN, !tm_.running);
    lv_label_set_text(tm_.foot, th_label(fresh ? "свайп: назад" : "низ: сброс"));
}

static void timer_watch(lv_timer_t *t) /* runs always: rings even when the app is closed */
{
    (void)t;
    if (net_time_ready()) shell_set_time(net_take_time()); /* NTP landed: adopt the wall clock */
    if (tm_.running && timer_left() == 0) {
        tm_.running = false;
        tm_.left_ms = (uint32_t)tm_.minutes * 60000;
        shell_home();
        heart_alarm(); /* the reactor takes the hit: a big surge */
        voice_say(VOICE_ALARM);
    }
}

static void timer_set_from_angle(void)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    float dx = p.x - SCR / 2, dy = p.y - SCR / 2;
    if (hypotf(dx, dy) < 140) return; /* the middle is for the button */
    float a = atan2f(dx, -dy) * 57.2958f;
    int m = (int)ceilf((a < 0 ? a + 360 : a) / 6);
    tm_.minutes = m < 1 ? 1 : m > 60 ? 60 : m;
    tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    timer_ui(NULL);
}

static void timer_drag(lv_event_t *e)
{
    (void)e;
    if (tm_.running || timer_left() != (uint32_t)tm_.minutes * 60000) return;
    timer_set_from_angle();
}

static void timer_start(lv_event_t *e)
{
    (void)e;
    if (tm_.running) tm_.left_ms = timer_left(), tm_.running = false;
    else tm_.end_tick = lv_tick_get() + tm_.left_ms, tm_.running = true;
    timer_ui(NULL);
}

static void timer_reset(lv_event_t *e)
{
    (void)e;
    tm_.running = false;
    tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    timer_ui(NULL);
}

/* top: start and pause; bottom: reset a used timer, or leave a fresh one */
static bool timer_button(int id)
{
    bool fresh = !tm_.running && timer_left() == (uint32_t)tm_.minutes * 60000;
    if (id == HEART_BTN_PWR) timer_start(NULL);
    else if (!fresh) timer_reset(NULL);
    else return false;
    return true;
}

static void timer_open(lv_obj_t *scr)
{
    if (!tm_.running && !tm_.left_ms) tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    tm_.open = true;
    tm_.head = th_header(scr, "таймер", 92);
    th_blocks(tm_.tc + TM_MM, 174, 163, "00", 11, 9);
    th_blocks(tm_.tc + TM_MMSS, 97, 163, "00:00", 11, 9);
    th_ring(tm_.tc + TM_RING, 60, 196, 9);
    tm_.tc[TM_KNOB] = tm_.tc[TM_KNOB + 1] = (th_cell_t){0, 0, 1, 1, TH_NONE};
    tm_.grid = th_cells(scr, tm_.tc, TM_KNOB + 2);
    tm_.sub = th_text_at(scr, th->tiny, th->dim, "", -1, 251);
    lv_obj_set_style_text_letter_space(tm_.sub, 2, 0);
    tm_.go = th_button_at(scr, 163, 286, 140, "старт", true, timer_start);
    tm_.pause = th_button_at(scr, 163, 286, 140, "пауза", false, timer_start);
    tm_.foot = th_footer(scr, "", 347);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, timer_drag, LV_EVENT_PRESSING, NULL);
    timer_ui(NULL);
    tm_.ui = lv_timer_create(timer_ui, 100, NULL);
}

static void timer_close(void)
{
    lv_timer_delete(tm_.ui);
    tm_.open = false;
}

/* ================= stopwatch: top starts and marks laps, bottom resets; tap pauses ================= */

#define MAX_LAPS 99
static struct {
    bool running;
    uint32_t start, acc; /* ms: when it last started, and what came before */
    uint32_t laps[MAX_LAPS];
    int n;
    lv_obj_t *grid, *cs, *lap_rows[3], *foot;
    lv_timer_t *ui;
    th_cell_t tc[147];
    int drawn;
} sw;

static uint32_t sw_elapsed(void) { return sw.acc + (sw.running ? lv_tick_elaps(sw.start) : 0); }

static void sw_draw(lv_timer_t *t)
{
    (void)t;
    if (!sw.grid) return;
    uint32_t e = sw_elapsed();
    char t2[32];
    snprintf(t2, sizeof t2, "%02u:%02u", (unsigned)(e / 60000 % 100), (unsigned)(e / 1000 % 60));
    th_blocks_show(sw.grid, sw.tc, t2, sw.running || !e ? th->text : th->dim);
    lv_label_set_text_fmt(sw.cs, ".%02u", (unsigned)(e / 10 % 100));
    int state = sw.n * 4 + sw.running * 2 + (e > 0);
    if (state == sw.drawn) return;
    sw.drawn = state;
    for (int k = 0; k < 3; k++) { /* the last three laps, newest first */
        int i = sw.n - 1 - k;
        if (i < 0) { lv_label_set_text(sw.lap_rows[k], ""); continue; }
        uint32_t lap = sw.laps[i] - (i ? sw.laps[i - 1] : 0);
        char key[16];
        snprintf(key, sizeof key, "кр %02d", i + 1);
        snprintf(t2, sizeof t2, "%02u:%02u.%02u", (unsigned)(lap / 60000), (unsigned)(lap / 1000 % 60), (unsigned)(lap / 10 % 100));
        th_leader(sw.lap_rows[k], key, t2, 234);
    }
    lv_label_set_text(sw.foot, th_label(sw.running ? "верх: круг   низ: сброс" : "верх: старт   низ: сброс"));
}

static bool sw_button(int id)
{
    if (id == HEART_BTN_PWR) { /* start, then a lap mark every press */
        if (!sw.running) sw.start = lv_tick_get(), sw.running = true;
        else if (sw.n < MAX_LAPS) sw.laps[sw.n++] = sw_elapsed();
    } else { /* reset, or leave once there is nothing to reset */
        if (!sw.running && !sw_elapsed()) return false;
        sw.running = false, sw.acc = 0, sw.n = 0;
    }
    sw_draw(NULL);
    return true;
}

static void sw_tap(lv_event_t *e) /* pause and go on */
{
    (void)e;
    if (sw.running) sw.acc = sw_elapsed(), sw.running = false;
    else if (sw.acc) sw.start = lv_tick_get(), sw.running = true;
    sw_draw(NULL);
}

static void sw_open(lv_obj_t *scr)
{
    th_header(scr, "секундомер", 48);
    th_blocks(sw.tc, 97, 97, "00:00", 11, 9);
    sw.grid = th_cells(scr, sw.tc, 147);
    sw.cs = th_text_at(scr, th->body, th->dim, "", -1, 186);
    const uint32_t ink[3] = {th->text, th->dim, th->mute};
    for (int k = 0; k < 3; k++) sw.lap_rows[k] = th_text_at(scr, th->tiny, ink[k], "", 116, 237 + k * 26);
    th_text_at(scr, th->tiny, th->mute, "тап: пауза", -1, 341);
    sw.foot = th_footer(scr, "", 367);
    sw.drawn = -1;
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, sw_tap, LV_EVENT_SHORT_CLICKED, NULL);
    sw_draw(NULL);
    sw.ui = lv_timer_create(sw_draw, 33, NULL);
}

static void sw_close(void)
{
    lv_timer_delete(sw.ui);
    sw.grid = NULL;
}

/* ================= noise: a sound level meter, the colour says how quiet it is ================= */

#define NZ_LO 20 /* the dial's range, dB */
#define NZ_HI 100
#define NZ_BARS 40 /* the last 20 s, a bar per half second */

static const struct { float below; uint32_t color; const char *word; } nz_bands[] = {
    {30, 0x22D3FF, "тишина"}, {40, 0x35E0B0, "тихо"}, {55, 0xFFD60A, "разговор"}, {70, 0xFF9F0A, "шумно"}, {999, 0xFF453A, "громко"},
};

static struct {
    lv_obj_t *arc, *num, *unit, *word, *span, *bars;
    th_cell_t cells[NZ_BARS];
    lv_timer_t *timer;
    float slow, peak, lo, hi, hist[NZ_BARS];
    int n, ticks;
} nz;

static int nz_band(float db)
{
    int i = 0;
    while (db >= nz_bands[i].below) i++;
    return i;
}

static void nz_reset(void) { nz.lo = 999, nz.hi = 0, nz.n = 0, nz.slow = 0; }

static void nz_update(lv_timer_t *t)
{
    (void)t;
    if (!mic_on()) return;
    float db = mic_db();
    nz.slow = nz.slow ? nz.slow + (db - nz.slow) * 0.1f : db; /* about a second: the number holds still enough to read */
    nz.peak = fmaxf(nz.peak, db);
    int b = nz_band(nz.slow);
    uint32_t c = nz_bands[b].color;
    lv_arc_set_value(nz.arc, (int32_t)fminf(NZ_HI, fmaxf(NZ_LO, db)));
    lv_obj_set_style_arc_color(nz.arc, lv_color_hex(nz_bands[nz_band(db)].color), LV_PART_INDICATOR);
    lv_label_set_text_fmt(nz.num, "%d", (int)lroundf(nz.slow));
    lv_obj_set_style_text_color(nz.num, lv_color_hex(c), 0);
    lv_label_set_text(nz.word, th_label(nz_bands[b].word));
    lv_obj_set_style_text_color(nz.word, lv_color_hex(c), 0);
    if (++nz.ticks % 5) return;
    /* every half second: a bar of the loudest moment in it, and the session's quietest and loudest */
    nz.lo = fminf(nz.lo, nz.slow), nz.hi = fmaxf(nz.hi, nz.peak);
    memmove(nz.hist, nz.hist + 1, sizeof nz.hist - sizeof nz.hist[0]);
    nz.hist[NZ_BARS - 1] = nz.peak, nz.peak = 0, nz.n++;
    for (int i = 0; i < NZ_BARS; i++) {
        float v = nz.hist[i];
        int h = v > 0 ? 3 + (int)(fminf(1, fmaxf(0, (v - NZ_LO) / (NZ_HI - NZ_LO))) * 44) : 3;
        nz.cells[i].y = (int16_t)(352 - h), nz.cells[i].h = (uint8_t)h;
        nz.cells[i].color = v > 0 ? nz_bands[nz_band(v)].color : th_off();
    }
    lv_obj_invalidate(nz.bars);
    char s[48];
    snprintf(s, sizeof s, "мин %d   макс %d", (int)lroundf(nz.lo), (int)lroundf(nz.hi));
    lv_label_set_text(nz.span, th_label(s));
}

static void nz_tap(lv_event_t *e) { (void)e; nz_reset(), memset(nz.hist, 0, sizeof nz.hist), nz.ticks = 4, nz_update(NULL); }

static void nz_close(void)
{
    if (nz.timer) lv_timer_delete(nz.timer), nz.timer = NULL;
}

static void nz_open(lv_obj_t *scr)
{
    nz_reset();
    memset(nz.hist, 0, sizeof nz.hist);
    nz.peak = 0, nz.ticks = 0;
    /* the dial: 20..100 dB over three quarters of a turn, open at the bottom */
    lv_obj_t *a = nz.arc = lv_arc_create(scr);
    lv_obj_set_size(a, 420, 420);
    lv_obj_center(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(a, 135);
    lv_arc_set_bg_angles(a, 0, 270);
    lv_arc_set_range(a, NZ_LO, NZ_HI);
    lv_arc_set_value(a, NZ_LO);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
    lv_obj_set_style_arc_width(a, 10, 0);
    lv_obj_set_style_arc_color(a, lv_color_hex(th->faint), 0);
    lv_obj_set_style_arc_width(a, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    nz.num = th_text(scr, th->digits, th->text, mic_on() ? "" : "--");
    lv_obj_align(nz.num, LV_ALIGN_CENTER, 0, -50);
    nz.unit = th_text(scr, th->small, th->dim, "");
    lv_label_set_text(nz.unit, "дБ"); /* the unit keeps its case */
    lv_obj_align(nz.unit, LV_ALIGN_CENTER, 0, 14);
    nz.word = th_text(scr, th->body, th->dim, mic_on() ? "" : "нет микрофона");
    lv_obj_align(nz.word, LV_ALIGN_CENTER, 0, 52);
    for (int i = 0; i < NZ_BARS; i++) nz.cells[i] = (th_cell_t){(int16_t)(SCR / 2 - NZ_BARS * 6 / 2 + i * 6), 349, 4, 3, th_off()};
    nz.bars = th_cells(scr, nz.cells, NZ_BARS);
    nz.span = th_text(scr, th->tiny, th_mute(), "");
    lv_obj_align(nz.span, LV_ALIGN_TOP_MID, 0, 364);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE); /* a tap starts the min/max and the bars over */
    lv_obj_add_event_cb(scr, nz_tap, LV_EVENT_SHORT_CLICKED, NULL);
    nz.timer = lv_timer_create(nz_update, 100, NULL);
    nz_update(NULL);
}

/* ================= games: a list of its own, opened from the menu ================= */

static void games_go(void *id) { shell_open(id); }
static void games_pick(lv_event_t *e) { lv_async_call(games_go, lv_event_get_user_data(e)); } /* after this screen is gone */

static void games_open(lv_obj_t *scr)
{
    th_header(scr, "игры", 40);
    int n = 0;
    for (int i = app_count; i < app_total; i++) n += apps[i].group && !strcmp(apps[i].group, "games");
    int pitch = 52, y = SCR / 2 - n * pitch / 2 + 8, k = 0;
    for (int i = app_count; i < app_total; i++) {
        if (!apps[i].group || strcmp(apps[i].group, "games")) continue;
        lv_obj_t *r = th_box(scr, 40, y + k * pitch, SCR - 80, pitch - 4, th->radius, th->bg);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, games_pick, LV_EVENT_CLICKED, (void *)apps[i].id);
        lv_obj_center(th_text(r, th->body, th->text, apps[i].name));
        k++;
    }
    th_footer(scr, "тап: играть", 400);
}

/* a shake for the toys: the jolt over gravity, with a rest so one shake is one throw */
static bool jolt(float ax, float ay, float az, float dt, float *rest)
{
    float j = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
    if ((*rest -= dt) > 0 || j < 0.7f) return false;
    *rest = 1.0f;
    return true;
}

/* ================= ball: roll onto the energy cores before the ring runs out ================= */
/* The rim is a ring of cells that empties; touching it starts the round over. */

#define ROUND_MS 20000 /* a full ring */
#define CORE_MS 2500    /* each core buys a little time back */
static struct {
    lv_obj_t *ball, *star, *score, *grid, *rows[2], *over;
    th_cell_t tc[60 + 96], ball_tc[9], star_tc[25];
    int32_t flash_ms;
    lv_timer_t *timer;
    float x, y, vx, vy, sx, sy, gx, gy, bx, by;
    bool calibrated, ended;
    int points, best;
    int32_t left_ms;
    uint32_t last;
} gm;

static void game_place_star(void)
{
    float a = (float)lv_rand(0, 6283) / 1000, r = (float)lv_rand(30, 150);
    gm.sx = SCR / 2 + cosf(a) * r, gm.sy = SCR / 2 + sinf(a) * r;
    lv_obj_set_pos(gm.star, (int32_t)gm.sx - lv_obj_get_width(gm.star) / 2, (int32_t)gm.sy - lv_obj_get_height(gm.star) / 2);
}

static void game_best(void)
{
    if (gm.points <= gm.best) return;
    if (gm.best >= 3) heart_game(HEART_GAME_RECORD); /* beat a real score: the reactor is amazed */
    gm.best = gm.points;
}

static void game_restart(void)
{
    gm.x = gm.y = SCR / 2, gm.vx = gm.vy = 0;
    gm.points = 0, gm.left_ms = ROUND_MS, gm.ended = false;
    lv_label_set_text_fmt(gm.score, "%s %04d // %s %04d", th_label("счёт"), gm.points, th_label("рекорд"), gm.best);
    lv_obj_remove_flag(gm.score, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gm.over, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(gm.ball, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(gm.star, LV_OBJ_FLAG_HIDDEN);
    game_place_star();
}

static void game_score(void)
{
    lv_label_set_text_fmt(gm.score, "%s %04d // %s %04d", th_label("счёт"), gm.points, th_label("рекорд"), gm.best);
}

static void game_ring(void)
{
    if (gm.ended) return;
    int lit = (int)((gm.left_ms * 60 + ROUND_MS - 1) / ROUND_MS);
    bool flash = gm.flash_ms > 0, on = gm.flash_ms / 100 % 2; /* three blinks when the rim is touched */
    for (int i = 0; i < 60; i++) th_cell_set(gm.grid, &gm.tc[i], flash ? (on ? th->text : th->off) : i < lit ? th->text : th->off);
}

static void game_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t el = lv_tick_elaps(gm.last);
    gm.last = lv_tick_get();
    if (gm.ended) return;
    float dt = fminf(el / 1000.0f, 0.05f);
    if ((gm.left_ms -= (int32_t)el) <= 0) { /* time's up */
        gm.ended = true, gm.left_ms = 0;
        game_best();
        char s[96];
        snprintf(s, sizeof s, "%04d", gm.points);
        th_leader(gm.rows[0], "счёт", s, 202);
        snprintf(s, sizeof s, "%04d", gm.best);
        th_leader(gm.rows[1], "рекорд", s, 202);
        lv_obj_add_flag(gm.score, LV_OBJ_FLAG_HIDDEN);
        gm.flash_ms = 0;
        lv_obj_remove_flag(gm.over, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(gm.ball, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(gm.star, LV_OBJ_FLAG_HIDDEN);
    }
    gm.flash_ms -= (int32_t)el;
    game_ring();
    gm.vx += gm.gx * 1600 * dt, gm.vy += gm.gy * 1600 * dt;
    gm.vx *= 0.985f, gm.vy *= 0.985f;
    gm.x += gm.vx * dt, gm.y += gm.vy * dt;
    float rim = 196 - 2 - 16;
    if (hypotf(gm.x - SCR / 2, gm.y - SCR / 2) > rim) { /* touched the rim: the count starts over */
        game_best();
        game_restart();
        gm.flash_ms = 600;
        return;
    }
    if (hypotf(gm.x - gm.sx, gm.y - gm.sy) < 38) {
        gm.points++;
        gm.left_ms = gm.left_ms + CORE_MS > ROUND_MS ? ROUND_MS : gm.left_ms + CORE_MS;
        game_score();
        voice_say(VOICE_TICK);
        game_place_star();
    }
    lv_obj_set_pos(gm.ball, (int32_t)gm.x - lv_obj_get_width(gm.ball) / 2, (int32_t)gm.y - lv_obj_get_height(gm.ball) / 2);
}

static void game_imu(float ax, float ay, float az, float dt)
{
    (void)az;
    if (!gm.calibrated) gm.bx = ax, gm.by = ay, gm.calibrated = true;
    float k = 1 - expf(-dt / 6.0f); /* slowly follow the way the keychain is held */
    gm.bx += (ax - gm.bx) * k, gm.by += (ay - gm.by) * k;
    gm.gx = -(ax - gm.bx), gm.gy = ay - gm.by; /* downhill on the screen */
}

static void game_tap(lv_event_t *e)
{
    (void)e;
    if (gm.ended) game_restart();
}

static bool game_button(int id) /* top starts a new round once time is up */
{
    if (id != HEART_BTN_PWR || !gm.ended) return false;
    game_restart();
    return true;
}

static lv_obj_t *cell_sprite(lv_obj_t *scr, th_cell_t *c, const char *const *rows, int n, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(scr);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, (int)strlen(rows[0]) * 11 - 2, n * 11 - 2);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    th_cells(o, c, th_pattern(c, rows, n, 0, 0, 11, 9, color));
    return o;
}

static void game_open(lv_obj_t *scr)
{
    int best = gm.best;
    memset(&gm, 0, sizeof gm);
    gm.best = best;
    gm.last = lv_tick_get();
    th_ring(gm.tc, 60, 216, 8);
    th_ring(gm.tc + 60, 96, 196, 3); /* the rim: touch it and the run starts over */
    gm.grid = th_cells(scr, gm.tc, 60 + 96);
    gm.score = th_text_at(scr, th->tiny, th->mute, "", -1, 97);
    /* a diamond: an energy core to collect */
    static const char *const core[] = {"00100", "01110", "11111", "01110", "00100"}, *const ball[] = {"111", "111", "111"};
    gm.star = cell_sprite(scr, gm.star_tc, core, 5, th->accent);
    gm.ball = cell_sprite(scr, gm.ball_tc, ball, 3, th->text);
    gm.over = lv_obj_create(scr); /* the end of a round: a plate, the score, again */
    lv_obj_remove_style_all(gm.over);
    lv_obj_set_size(gm.over, SCR, SCR);
    lv_obj_remove_flag(gm.over, LV_OBJ_FLAG_CLICKABLE);
    th_plate(gm.over, 83, 140, 300, 48, th->body, "время вышло", false, NULL);
    for (int i = 0; i < 2; i++) gm.rows[i] = th_text_at(gm.over, th->tiny, i ? th->dim : th->text, "", 132, 213 + i * 26);
    th_button_at(gm.over, 153, 282, 160, "ещё раз", true, game_tap);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, game_tap, LV_EVENT_CLICKED, NULL);
    game_restart();
    gm.timer = lv_timer_create(game_tick, 16, NULL);
}

static void game_close(void) { lv_timer_delete(gm.timer); }

/* ================= endless noughts and crosses: three marks each, the fourth takes the oldest away ======== */
/* Against J.A.R.V.I.S. (you are X and start) or with a friend, passing it over. The mark that goes next is shown faint.
   No draws: someone wins sooner or later. */

typedef struct { uint8_t b[9]; int8_t q[2][3]; uint8_t n[2]; } xo_t;

static struct {
    xo_t st;
    lv_obj_t *x[9][2], *o[9], *status, *chips[2];
    lv_timer_t *think;
    int turn, won, line, mode, wins[2][2]; /* mode 0: with J.A.R.V.I.S., 1: with a friend; wins per mode */
} xo;

static const uint8_t xo_lines[8][3] = {{0, 1, 2}, {3, 4, 5}, {6, 7, 8}, {0, 3, 6}, {1, 4, 7}, {2, 5, 8}, {0, 4, 8}, {2, 4, 6}};

static void xo_place(xo_t *s, int p, int c)
{
    if (s->n[p] == 3) { /* the oldest goes */
        s->b[s->q[p][0]] = 0;
        s->q[p][0] = s->q[p][1], s->q[p][1] = s->q[p][2], s->n[p] = 2;
    }
    s->b[c] = (uint8_t)(p + 1), s->q[p][s->n[p]++] = (int8_t)c;
}

static int xo_line(const xo_t *s, int p) /* the winning line, or -1 */
{
    for (int i = 0; i < 8; i++)
        if (s->b[xo_lines[i][0]] == p + 1 && s->b[xo_lines[i][1]] == p + 1 && s->b[xo_lines[i][2]] == p + 1) return i;
    return -1;
}

static int xo_search(const xo_t *s, int p, int depth) /* the best J.A.R.V.I.S. (1) can force, depth moves ahead */
{
    int best = p ? -100 : 100;
    for (int c = 0; c < 9; c++) {
        if (s->b[c]) continue;
        xo_t t = *s;
        xo_place(&t, p, c);
        int v = xo_line(&t, p) >= 0 ? (p ? 50 + depth : -50 - depth) : depth ? xo_search(&t, !p, depth - 1) : 0;
        best = p ? (v > best ? v : best) : (v < best ? v : best);
    }
    return best;
}

static int xo_pick(void)
{
    int moves[9], n = 0, best = -1000, pick = -1;
    for (int c = 0; c < 9; c++) if (!xo.st.b[c]) moves[n++] = c;
    for (int i = n - 1; i > 0; i--) { int j = (int)lv_rand(0, (uint32_t)i), t = moves[i]; moves[i] = moves[j], moves[j] = t; }
    for (int i = 0; i < n; i++) {
        xo_t t = xo.st;
        xo_place(&t, 1, moves[i]);
        if (xo_line(&t, 1) >= 0) return moves[i]; /* a win is never missed */
        int v = xo_search(&t, 0, 4);
        if (v > best) best = v, pick = moves[i];
    }
    if (lv_rand(0, 99) < 20) pick = moves[lv_rand(0, (uint32_t)n - 1)]; /* it is a reactor, not a computer: sometimes it slips */
    return pick;
}

static void xo_draw(void)
{
    for (int c = 0; c < 9; c++) {
        int who = xo.st.b[c];
        /* the oldest mark of whoever moves next fades: it is the one that goes */
        bool going = who && xo.won < 0 && xo.st.n[who - 1] == 3 && xo.st.q[who - 1][0] == c && who - 1 == xo.turn;
        bool lit = xo.won >= 0 && xo.line >= 0 && (xo_lines[xo.line][0] == c || xo_lines[xo.line][1] == c || xo_lines[xo.line][2] == c);
        lv_opa_t opa = going ? LV_OPA_30 : xo.won >= 0 && !lit ? LV_OPA_40 : LV_OPA_COVER;
        for (int k = 0; k < 2; k++) lv_obj_set_flag(xo.x[c][k], LV_OBJ_FLAG_HIDDEN, who != 1), lv_obj_set_style_opa(xo.x[c][k], opa, 0);
        lv_obj_set_flag(xo.o[c], LV_OBJ_FLAG_HIDDEN, who != 2), lv_obj_set_style_opa(xo.o[c], opa, 0);
    }
    static const char *const say[2][4] = {{"ты выиграл", "джарвис выиграл", "твой ход", "джарвис думает"},
                                          {"крестики выиграли", "нолики выиграли", "ход крестиков", "ход ноликов"}};
    char s[64];
    snprintf(s, sizeof s, "%s   %d:%d", say[xo.mode][xo.won >= 0 ? xo.won : 2 + xo.turn], xo.wins[xo.mode][0], xo.wins[xo.mode][1]);
    lv_label_set_text(xo.status, th_label(s));
    for (int i = 0; i < 2; i++) {
        bool on = i == xo.mode;
        lv_obj_set_style_bg_opa(xo.chips[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(xo.chips[i], on ? 0 : 2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(xo.chips[i], 0), lv_color_hex(on ? th->bg : th->dim), 0);
    }
}

static void xo_end(int p)
{
    xo.won = p, xo.line = xo_line(&xo.st, p), xo.wins[xo.mode][p]++;
    if (xo.mode) { voice_say(VOICE_HAPPY); return; }
    heart_game(p ? HEART_GAME_WON : HEART_GAME_LOST); /* the reactor flashes for its win, stutters for yours */
    voice_say(p ? VOICE_HAPPY : VOICE_SAD);
}

static void xo_pip(lv_timer_t *t)
{
    (void)t;
    xo.think = NULL;
    xo_place(&xo.st, 1, xo_pick());
    voice_say(VOICE_TICK);
    if (xo_line(&xo.st, 1) >= 0) xo_end(1);
    else xo.turn = 0;
    xo_draw();
}

static void xo_new(void)
{
    memset(&xo.st, 0, sizeof xo.st);
    xo.turn = 0, xo.won = -1, xo.line = -1;
    xo_draw();
}

static void xo_tap(lv_event_t *e)
{
    (void)e;
    if (xo.won >= 0) { xo_new(); return; }
    if (xo.turn && !xo.mode) return; /* J.A.R.V.I.S.'s move */
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int cx = (p.x - (SCR / 2 - 144)) / 96, cy = (p.y - (SCR / 2 - 144)) / 96;
    if (p.x < SCR / 2 - 144 || p.y < SCR / 2 - 144 || cx > 2 || cy > 2) return;
    int c = cy * 3 + cx;
    if (xo.st.b[c]) return;
    int me = xo.mode ? xo.turn : 0;
    xo_place(&xo.st, me, c);
    voice_say(VOICE_TICK);
    if (xo_line(&xo.st, me) >= 0) xo_end(me);
    else if (xo.mode) xo.turn = !xo.turn; /* hand it over */
    else xo.turn = 1, xo.think = lv_timer_create(xo_pip, 550, NULL), lv_timer_set_repeat_count(xo.think, 1);
    xo_draw();
}

static void xo_close(void)
{
    if (xo.think) lv_timer_delete(xo.think), xo.think = NULL;
}

static void xo_mode(lv_event_t *e)
{
    xo_close();
    xo.mode = (int)(intptr_t)lv_event_get_user_data(e);
    xo_new();
}

static void xo_open(lv_obj_t *scr)
{
    int x0 = SCR / 2 - 144, y0 = SCR / 2 - 144;
    uint32_t o_ink = th->accent;
    for (int i = 1; i < 3; i++) { /* the grid */
        th_box(scr, x0 + i * 96 - 2, y0 + 10, 4, 288 - 20, 2, th->faint);
        th_box(scr, x0 + 10, y0 + i * 96 - 2, 288 - 20, 4, 2, th->faint);
    }
    static lv_point_precise_t diag[2][2] = {{{0, 0}, {48, 48}}, {{48, 0}, {0, 48}}};
    for (int c = 0; c < 9; c++) {
        int cx = x0 + c % 3 * 96 + 48, cy = y0 + c / 3 * 96 + 48;
        for (int k = 0; k < 2; k++) {
            lv_obj_t *l = xo.x[c][k] = lv_line_create(scr);
            lv_line_set_points(l, diag[k], 2);
            lv_obj_set_style_line_width(l, 8, 0);
            lv_obj_set_style_line_rounded(l, false, 0);
            lv_obj_set_style_line_color(l, lv_color_hex(th->text), 0);
            lv_obj_set_pos(l, cx - 24, cy - 24);
        }
        lv_obj_t *o = xo.o[c] = th_box(scr, cx - 28, cy - 28, 56, 56, LV_RADIUS_CIRCLE, th->bg);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 8, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(o_ink), 0);
    }
    xo.status = th_text_at(scr, th->small, th->dim, "", -1, 52);
    /* who you play with: J.A.R.V.I.S. or a friend */
    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 392);
    static const char *const names[2] = {"с джарвисом", "с другом"};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *c = xo.chips[i] = lv_obj_create(row);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 6, 0);
        lv_obj_set_style_radius(c, th->radius, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(th->accent), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(th->faint), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, xo_mode, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        th_text(c, th->tiny_bold, th->dim, names[i]);
    }
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, xo_tap, LV_EVENT_CLICKED, NULL);
    xo_new();
}

/* ================= the magic 8 ball: shake it or tap, a triangle floats up with the answer ======== */

static const char *const eight_says[] = {
    "Бесспорно", "Предрешено", "Никаких сомнений", "Определённо да", "Можешь быть уверен в этом",
    "Мне кажется — да", "Вероятнее всего", "Хорошие перспективы", "Знаки говорят — да", "Да",
    "Пока не ясно, попробуй снова", "Спроси позже", "Лучше не рассказывать", "Сейчас нельзя предсказать", "Сконцентрируйся и спроси опять",
    "Даже не думай", "Мой ответ — нет", "По моим данным — нет", "Перспективы не очень хорошие", "Весьма сомнительно",
};

static struct {
    lv_obj_t *ball, *eight, *tri, *says;
    lv_draw_buf_t *tri_buf;
    float rest;
    bool asking;
} e8;

static void e8_shake_exec(void *o, int32_t v) /* the ball rocks, less and less */
{
    lv_obj_set_style_translate_x(o, (int32_t)(sinf(v * 0.05f) * (1000 - v) / 60), 0);
}

static void e8_float_exec(void *o, int32_t v) /* up out of the dark liquid */
{
    lv_obj_set_style_opa(o, (lv_opa_t)(v * 255 / 1000), 0);
    lv_obj_set_style_translate_y(o, (1000 - v) / 50, 0);
}

static void e8_shown(lv_anim_t *a) { (void)a; e8.asking = false; }

static void e8_reveal(lv_anim_t *a)
{
    (void)a;
    lv_obj_add_flag(e8.eight, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(e8.says, th_label(eight_says[lv_rand(0, sizeof eight_says / sizeof eight_says[0] - 1)]));
    lv_obj_remove_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t b;
    lv_anim_init(&b);
    lv_anim_set_var(&b, e8.tri);
    lv_anim_set_exec_cb(&b, e8_float_exec);
    lv_anim_set_values(&b, 0, 1000);
    lv_anim_set_duration(&b, 1400);
    lv_anim_set_path_cb(&b, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&b, e8_shown);
    lv_anim_start(&b);
}

static void e8_ask(void)
{
    if (e8.asking) return;
    e8.asking = true;
    lv_obj_add_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(e8.eight, LV_OBJ_FLAG_HIDDEN);
    voice_say(VOICE_HM);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, e8.eight); /* only the white disc rocks: moving the whole window redraws all of it */
    lv_anim_set_exec_cb(&a, e8_shake_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 700);
    lv_anim_set_completed_cb(&a, e8_reveal);
    lv_anim_start(&a);
}

static void e8_tap(lv_event_t *e) { (void)e; e8_ask(); }
static bool e8_button(int id) { if (id != HEART_BTN_PWR) return false; e8_ask(); return true; }
static void e8_imu(float ax, float ay, float az, float dt) { if (jolt(ax, ay, az, dt, &e8.rest)) e8_ask(); }

static void e8_close(void)
{
    lv_anim_delete(e8.eight, e8_shake_exec);
    lv_anim_delete(e8.tri, e8_float_exec);
    e8.asking = false;
}

static float edge(float px, float py, float x1, float y1, float x2, float y2) /* signed distance, inside positive */
{
    return ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) / hypotf(x2 - x1, y2 - y1);
}

static void e8_open(lv_obj_t *scr)
{
    e8.rest = 0.5f, e8.asking = false;
    /* the window of the ball: a dark disc; the triangle of the die inside, point down, drawn once */
    lv_obj_t *b = e8.ball = th_box(scr, SCR / 2 - 190, SCR / 2 - 190, 380, 380, LV_RADIUS_CIRCLE, 0x060E1E);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x12345A), 0);
    lv_obj_t *disc = e8.eight = th_box(b, 190 - 80, 190 - 80, 160, 160, LV_RADIUS_CIRCLE, 0xEAF6FF);
    lv_obj_t *n8 = th_text(disc, th->digits, 0x060E1E, "8");
    lv_obj_center(n8);
    const int tw = 300, tht = 250;
    if (!e8.tri_buf) {
        e8.tri_buf = lv_draw_buf_create(tw, tht, LV_COLOR_FORMAT_ARGB8888, 0);
        uint32_t *px = (uint32_t *)e8.tri_buf->data;
        for (int y = 0; y < tht; y++)
            for (int x = 0; x < tw; x++) { /* inside all three edges, antialiased by the nearest one */
                float d = fminf(edge(x + 0.5f, y + 0.5f, 2, 2, tw - 2, 2), fminf(edge(x + 0.5f, y + 0.5f, tw - 2, 2, tw / 2.0f, tht - 2),
                                                                             edge(x + 0.5f, y + 0.5f, tw / 2.0f, tht - 2, 2, 2)));
                float a = d > 1 ? 1 : d < 0 ? 0 : d;
                px[(size_t)y * (e8.tri_buf->header.stride / 4) + x] = (uint32_t)(a * 255) << 24 | 0x1B9FE0;
            }
    }
    e8.tri = lv_image_create(b);
    lv_image_set_src(e8.tri, e8.tri_buf);
    lv_obj_align(e8.tri, LV_ALIGN_CENTER, 0, 12);
    e8.says = th_text(e8.tri, th->small, 0xFFFFFF, "");
    lv_obj_set_width(e8.says, 190);
    lv_label_set_long_mode(e8.says, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(e8.says, 2, 0);
    lv_obj_align(e8.says, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_add_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, e8_tap, LV_EVENT_CLICKED, NULL);
}

/* ================= heads or tails: tossed up, turning over, lands on one side ================= */

static struct {
    lv_obj_t *coin, *heads, *tails, *tri[3], *word, *tally;
    lv_point_precise_t tri_pts[3][2], tri_base[3][2]; /* live and resting shapes: lv_line_set_points keeps the pointer, so the array must outlive the frames */
    int face, turns, count[2];
    float rest;
    bool flying;
} cn;

static void cn_show(int face)
{
    lv_obj_set_flag(cn.heads, LV_OBJ_FLAG_HIDDEN, face != 0);
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, face != 1);
}

static void cn_exec(void *o, int32_t v)
{
    (void)o;
    float t = v / 1000.0f, th_ = t * cn.turns * 3.14159f;
    /* up and down in an arc while it turns over: seen edge-on it is a thin line, past that the other side.
       Squashed by its height, not a transform: a transform draws the coin into a layer every frame (~50 ms on the board) */
    float k = fmaxf(0.06f, fabsf(cosf(th_)));
    int h = (int)(200 * k);
    lv_obj_set_height(cn.coin, h);
    lv_obj_set_y(cn.coin, SCR / 2 - 20 - h / 2 - (int32_t)(120 * 4 * t * (1 - t)));
    for (int i = 0; i < 3; i++) { /* the reactor mark's lines, their y pulled in by k */
        for (int j = 0; j < 2; j++) {
            cn.tri_pts[i][j].x = cn.tri_base[i][j].x;
            cn.tri_pts[i][j].y = 100 + (cn.tri_base[i][j].y - 100) * k;
        }
        lv_line_set_points(cn.tri[i], cn.tri_pts[i], 2);
        lv_obj_invalidate(cn.tri[i]);
    }
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, true);
    int face = (cn.face + (int)((th_ + 1.5708f) / 3.14159f)) & 1;
    lv_obj_set_flag(cn.heads, LV_OBJ_FLAG_HIDDEN, face != 0);
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, face != 1 || k < 0.6f); /* the one only once it reads */
    if (face == 1) lv_obj_center(cn.tails);
}

static void cn_landed(lv_anim_t *a)
{
    (void)a;
    cn.face = (cn.face + cn.turns) & 1, cn.flying = false;
    cn_exec(NULL, 1000);
    cn_show(cn.face);
    cn.count[cn.face]++;
    lv_label_set_text(cn.word, th_label(cn.face ? "решка" : "орёл"));
    char s[48];
    snprintf(s, sizeof s, "орёл %d   решка %d", cn.count[0], cn.count[1]);
    lv_label_set_text(cn.tally, th_label(s));
    voice_say(VOICE_TICK);
}

static void cn_toss(void)
{
    if (cn.flying) return;
    cn.flying = true, cn.turns = (int)lv_rand(7, 12);
    lv_label_set_text(cn.word, "");
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &cn);
    lv_anim_set_exec_cb(&a, cn_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 1300);
    lv_anim_set_completed_cb(&a, cn_landed);
    lv_anim_start(&a);
}

static void cn_tap(lv_event_t *e) { (void)e; cn_toss(); }
static bool cn_button(int id) { if (id != HEART_BTN_PWR) return false; cn_toss(); return true; }
static void cn_imu(float ax, float ay, float az, float dt) { if (jolt(ax, ay, az, dt, &cn.rest)) cn_toss(); }
static void cn_close(void) { lv_anim_delete(&cn, cn_exec), cn.flying = false; }

static void cn_open(lv_obj_t *scr)
{
    cn.rest = 0.5f, cn.flying = false;
    lv_obj_t *c = cn.coin = th_box(scr, SCR / 2 - 100, SCR / 2 - 120, 200, 200, LV_RADIUS_CIRCLE, 0xD9A441);
    lv_obj_set_style_border_width(c, 10, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xB07F2A), 0);
    /* heads: the reactor's triangle; tails: a one. Stark gold both ways. */
    cn.heads = th_box(c, 0, 0, 200, 200, 0, 0);
    lv_obj_set_style_bg_opa(cn.heads, LV_OPA_TRANSP, 0);
    static const lv_point_precise_t tri[3][2] = {{{62, 78}, {138, 78}}, {{62, 78}, {100, 144}}, {{138, 78}, {100, 144}}};
    for (int i = 0; i < 3; i++) {
        memcpy(cn.tri_pts[i], tri[i], sizeof tri[i]);
        memcpy(cn.tri_base[i], tri[i], sizeof tri[i]);
        cn.tri[i] = lv_line_create(cn.heads);
        lv_line_set_points(cn.tri[i], cn.tri_pts[i], 2);
        lv_obj_set_style_line_width(cn.tri[i], 10, 0);
        lv_obj_set_style_line_rounded(cn.tri[i], true, 0);
        lv_obj_set_style_line_color(cn.tri[i], lv_color_hex(0x7A5517), 0);
    }
    cn.tails = th_text(c, th->digits, 0x7A5517, "1");
    lv_obj_center(cn.tails);
    cn_show(cn.face);
    cn.word = th_text(scr, th->body, th->text, "");
    lv_obj_align(cn.word, LV_ALIGN_TOP_MID, 0, 330);
    cn.tally = th_text(scr, th->tiny, th->dim, "");
    lv_obj_align(cn.tally, LV_ALIGN_TOP_MID, 0, 374);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, cn_tap, LV_EVENT_CLICKED, NULL);
}

/* ================= a die in a cup: a shake drops it in, it knocks about and stops, then rises to show ======= */
/* Looking down into a cup: x right, y down, d the depth below the rim (into the screen); faces toward you have normals
   with z < 0. Nearer is bigger: scale = (F + D_REST) / (F + d). The cube is drawn by hand into a small ARGB image
   (three faces at most, flat-shaded, pips by distance), a few ms a frame. */

#define DIE_H 40.0f      /* half the edge at rest on the floor, px */
#define DIE_IMG 248
#define CUP_F 300.0f     /* perspective */
#define CUP_FLOOR 260.0f /* the floor's depth */
#define D_REST (CUP_FLOOR - DIE_H)
#define D_SHOW 12.0f     /* where it rises to, just under the rim: big, to be read */
#define CUP_R 165.0f     /* the wall */
enum { DC_SHOW, DC_FALL, DC_REST, DC_RISE };

static struct {
    lv_obj_t *img, *shadow;
    lv_draw_buf_t *buf;
    lv_timer_t *timer;
    float x, y, d, vx, vy, vd, w[3], R[3][3], rest, t, from[3];
    int phase, ext, face;
    bool dirty;
} dc;

/* local axes: +z 1, -z 6, +x 2, -x 5, +y 3, -y 4 (opposite faces add up to 7) */
static const int8_t dc_axes[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
static const uint8_t dc_value[6] = {1, 6, 2, 5, 3, 4};
/* pips on the 3x3 spots: bit (row * 3 + col), rows and columns -1..1 */
static const uint16_t dc_pips[7] = {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};

static void dc_rotate(float ax, float ay, float az, float ang) /* R = rot(axis, ang) * R, axis normalised */
{
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float M[3][3] = {{t * ax * ax + c, t * ax * ay - s * az, t * ax * az + s * ay},
                     {t * ax * ay + s * az, t * ay * ay + c, t * ay * az - s * ax},
                     {t * ax * az - s * ay, t * ay * az + s * ax, t * az * az + c}};
    float N[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) N[i][j] = M[i][0] * dc.R[0][j] + M[i][1] * dc.R[1][j] + M[i][2] * dc.R[2][j];
    /* keep it a rotation: Gram-Schmidt on the columns */
    for (int j = 0; j < 3; j++) {
        for (int k = 0; k < j; k++) {
            float d = N[0][j] * N[0][k] + N[1][j] * N[1][k] + N[2][j] * N[2][k];
            for (int i = 0; i < 3; i++) N[i][j] -= d * N[i][k];
        }
        float l = sqrtf(N[0][j] * N[0][j] + N[1][j] * N[1][j] + N[2][j] * N[2][j]);
        for (int i = 0; i < 3; i++) dc.R[i][j] = N[i][j] / l;
    }
    dc.dirty = true;
}

static void dc_world(int f, float out[3]) /* face f's outward normal in the world */
{
    for (int i = 0; i < 3; i++) out[i] = dc.R[i][0] * dc_axes[f][0] + dc.R[i][1] * dc_axes[f][1] + dc.R[i][2] * dc_axes[f][2];
}

static void dc_draw(float H) /* H: half the edge on screen, px */
{
    uint32_t *px = (uint32_t *)dc.buf->data;
    int stride = (int)dc.buf->header.stride / 4;
    int c0 = DIE_IMG / 2 - dc.ext - 2, c1 = DIE_IMG / 2 + dc.ext + 2; /* only where the last one was */
    c0 = c0 < 0 ? 0 : c0, c1 = c1 > DIE_IMG ? DIE_IMG : c1;
    for (int y = c0; y < c1; y++) memset(px + y * stride + c0, 0, (size_t)(c1 - c0) * 4);
    dc.ext = (int)(H * 1.75f) + 2;
    uint32_t body = th->text, pip = th->bg;
    for (int f = 0; f < 6; f++) {
        float n[3];
        dc_world(f, n);
        if (n[2] > -0.06f) continue; /* facing away, or edge-on */
        /* the face's in-plane axes: the two local axes other than its own */
        int own = dc_axes[f][0] ? 0 : dc_axes[f][1] ? 1 : 2, a = (own + 1) % 3, b = (own + 2) % 3;
        float eu[2] = {dc.R[0][a] * H, dc.R[1][a] * H}, ev[2] = {dc.R[0][b] * H, dc.R[1][b] * H};
        float cx = DIE_IMG / 2.0f + n[0] * H, cy = DIE_IMG / 2.0f + n[1] * H;
        float det = eu[0] * ev[1] - eu[1] * ev[0];
        if (fabsf(det) < 1) continue;
        float ad = fabsf(det), hu = ad / hypotf(ev[0], ev[1]), hv = ad / hypotf(eu[0], eu[1]), scale = sqrtf(ad);
        /* flat shading: a light up and to the left, in front */
        float lit = 0.62f + 0.38f * fmaxf(0, -0.4f * n[0] - 0.5f * n[1] - 0.77f * n[2]);
        uint32_t r = (uint32_t)(((body >> 16) & 255) * lit), g = (uint32_t)(((body >> 8) & 255) * lit), bl = (uint32_t)((body & 255) * lit);
        float ext = fabsf(eu[0]) + fabsf(ev[0]), eyt = fabsf(eu[1]) + fabsf(ev[1]);
        int x0 = (int)fmaxf(0, cx - ext - 1), x1 = (int)fminf(DIE_IMG - 1, cx + ext + 1);
        int y0 = (int)fmaxf(0, cy - eyt - 1), y1 = (int)fminf(DIE_IMG - 1, cy + eyt + 1);
        uint16_t spots = dc_pips[dc_value[f]];
        float r_in = fmaxf(0, 0.19f - 0.5f / scale), r_out = 0.19f + 0.5f / scale, r_in2 = r_in * r_in, r_out2 = r_out * r_out;
        for (int y = y0; y <= y1; y++) {
            float dy = y + 0.5f - cy, dx = x0 + 0.5f - cx;
            float u = (dx * ev[1] - dy * ev[0]) / det, v = (dy * eu[0] - dx * eu[1]) / det;
            float du = ev[1] / det, dv = -eu[1] / det;
            for (int x = x0; x <= x1; x++, u += du, v += dv) {
                float edge2 = fminf((1 - fabsf(u)) * hu, (1 - fabsf(v)) * hv) + 0.5f;
                if (edge2 <= 0) continue;
                float cov = edge2 > 1 ? 1 : edge2;
                /* the nearest of the nine spots, and whether this face has a pip there (no sqrt or round per pixel:
                   the ESP32 has neither in hardware) */
                int cu = u > 0.25f ? 2 : u < -0.25f ? 0 : 1, cv = v > 0.25f ? 2 : v < -0.25f ? 0 : 1;
                float k = 0; /* how much of the pip covers the pixel */
                if (spots >> (cv * 3 + cu) & 1) {
                    float pu = u - (cu - 1) * 0.5f, pv = v - (cv - 1) * 0.5f, dd = pu * pu + pv * pv;
                    if (dd < r_in2) k = 1;
                    else if (dd < r_out2) k = (0.19f - sqrtf(dd)) * scale + 0.5f;
                }
                float rim = fabsf(u) > 0.93f || fabsf(v) > 0.93f ? 0.86f : 1; /* the edges a touch darker */
                uint32_t cr = (uint32_t)((r * rim) * (1 - k) + ((pip >> 16) & 255) * k);
                uint32_t cg = (uint32_t)((g * rim) * (1 - k) + ((pip >> 8) & 255) * k);
                uint32_t cb = (uint32_t)((bl * rim) * (1 - k) + (pip & 255) * k);
                uint32_t *p = &px[y * stride + x], old = *p, oa = old >> 24;
                uint32_t na = (uint32_t)(cov * 255);
                if (oa && na < 255) { /* the seam with a face drawn before: blend over it */
                    float t = cov;
                    cr = (uint32_t)(cr * t + ((old >> 16) & 255) * (1 - t));
                    cg = (uint32_t)(cg * t + ((old >> 8) & 255) * (1 - t));
                    cb = (uint32_t)(cb * t + (old & 255) * (1 - t));
                    na = oa > na ? oa : na;
                }
                *p = na << 24 | cr << 16 | cg << 8 | cb;
            }
        }
    }
    lv_obj_invalidate(dc.img);
    dc.dirty = false;
}

static float dc_square(float k) /* turn the face most toward you a share k of the way to facing you square; the angle left */
{
    int best = 0;
    float bz = 1, n[3];
    for (int f = 0; f < 6; f++) { dc_world(f, n); if (n[2] < bz) bz = n[2], best = f; }
    dc_world(best, n);
    dc.face = dc_value[best];
    float ax = -n[1], ay = n[0], s = hypotf(ax, ay); /* n x (0,0,-1) */
    float ang = atan2f(s, -n[2]);
    if (s > 1e-4f) dc_rotate(ax / s, ay / s, 0, ang * k);
    return ang;
}

static void dc_straighten(float k) /* turn it about the view so its edges run square to the screen */
{
    for (int j = 0; j < 3; j++) {
        if (fabsf(dc.R[2][j]) > 0.5f) continue; /* an axis lying in the screen's plane */
        float th_ = atan2f(dc.R[1][j], dc.R[0][j]), q = 1.5707963f;
        dc_rotate(0, 0, 1, -(th_ - roundf(th_ / q) * q) * k);
        return;
    }
}

static void dc_throw(float dx, float dy)
{
    float l = hypotf(dx, dy), a = l > 0.3f ? atan2f(dy, dx) : lv_rand(0, 6283) / 1000.0f, sp = 500 + lv_rand(0, 500);
    dc.vx += cosf(a) * sp, dc.vy += sinf(a) * sp;
    if (dc.phase != DC_FALL) dc.vd = 250;          /* out of the hand, down into the cup */
    else if (dc.d > D_REST - 4) dc.vd = -(float)(450 + lv_rand(0, 350)); /* on the floor: the cup jumps it up */
    for (int i = 0; i < 3; i++) dc.w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * 16;
    dc.phase = DC_FALL;
}

static void dc_imu(float ax, float ay, float az, float dt)
{
    /* only a shake throws it: tilting does nothing */
    float j = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
    if ((dc.rest -= dt) <= 0 && j > 0.6f) dc.rest = 0.3f, dc_throw(-ax, ay); /* the way the hand jerked */
}

static void dc_show(void) /* place the image and its shadow for where it is now */
{
    float sc = (CUP_F + D_REST) / (CUP_F + dc.d), fl = (CUP_F + D_REST) / (CUP_F + CUP_FLOOR);
    if (dc.dirty) dc_draw(DIE_H * sc), dc.dirty = false;
    /* only the part with the cube in it goes to the screen: the image's empty margin would cost a blend every frame */
    int side = dc.ext * 2 < DIE_IMG ? dc.ext * 2 : DIE_IMG;
    lv_obj_set_size(dc.img, side, side);
    lv_obj_set_pos(dc.img, (int32_t)(SCR / 2 + dc.x * sc - side / 2), (int32_t)(SCR / 2 + dc.y * sc - side / 2));
    float up = fmaxf(0, D_REST - dc.d) / D_REST; /* 0 on the floor, 1 at the rim */
    int ss = (int)(DIE_H * 2.6f * fl * (1 + up * 0.6f));
    lv_obj_set_size(dc.shadow, ss, ss);
    lv_obj_set_pos(dc.shadow, (int32_t)(SCR / 2 + dc.x * fl - ss / 2), (int32_t)(SCR / 2 + dc.y * fl - ss / 2));
    lv_obj_set_style_bg_opa(dc.shadow, (lv_opa_t)(170 * (1 - up * 0.8f)), 0);
}

static void dc_step(lv_timer_t *t)
{
    (void)t;
    static uint32_t last;
    float dt = fminf(0.04f, fmaxf(0.004f, lv_tick_elaps(last) / 1000.0f)); /* by the clock: frames come when they can */
    last = lv_tick_get();
    float moved = 0;
    if (dc.phase == DC_FALL) {
        dc.vd += 2600 * dt;
        dc.x += dc.vx * dt, dc.y += dc.vy * dt, dc.d += dc.vd * dt;
        bool floor = false;
        if (dc.d >= D_REST) { /* the floor: it bounces lower each time, a knock tumbles it */
            dc.d = D_REST;
            if (dc.vd > 0) {
                float hit = dc.vd;
                dc.vd = hit > 150 ? -0.38f * hit : 0;
                if (hit > 150) /* a real bounce tumbles it; just lying there must not */
                    for (int i = 0; i < 3; i++) dc.w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * hit / 90;
                if (hit > 180) voice_say(VOICE_TICK);
            }
            floor = dc.vd == 0;
        }
        float r = CUP_R - DIE_H * 1.3f, dd = hypotf(dc.x, dc.y);
        if (dd > r) { /* the wall */
            float nx = dc.x / dd, ny = dc.y / dd, vn = dc.vx * nx + dc.vy * ny;
            dc.x = nx * r, dc.y = ny * r;
            if (vn > 0) {
                dc.vx -= 1.6f * vn * nx, dc.vy -= 1.6f * vn * ny;
                for (int i = 0; i < 3; i++) dc.w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * vn / 70;
                if (vn > 120) voice_say(VOICE_TICK);
            }
        }
        float speed = hypotf(dc.vx, dc.vy);
        if (floor) { /* on the floor it rolls the way it goes and slows down */
            float drag = expf(-dt * 2.6f), k = 1 - expf(-dt * 3.0f);
            dc.vx *= drag, dc.vy *= drag;
            float roll[3] = {dc.vy / DIE_H, -dc.vx / DIE_H, 0};
            if (speed < 70) for (int i = 0; i < 3; i++) dc.w[i] *= expf(-dt * 8); /* slow: it stops rolling and lies down */
            else for (int i = 0; i < 3; i++) dc.w[i] += (roll[i] - dc.w[i]) * k;
        }
        float wl = sqrtf(dc.w[0] * dc.w[0] + dc.w[1] * dc.w[1] + dc.w[2] * dc.w[2]);
        if (wl > 0.01f) dc_rotate(dc.w[0] / wl, dc.w[1] / wl, dc.w[2] / wl, wl * dt);
        if (floor && speed < 70 && dc_square(fminf(1, dt * 7)) < 0.02f && speed < 15)
            dc.phase = DC_REST, dc.t = 0.35f, dc.vx = dc.vy = dc.vd = 0, memset(dc.w, 0, sizeof dc.w);
        moved = 1;
    } else if (dc.phase == DC_REST && (dc.t -= dt) <= 0) {
        dc.phase = DC_RISE, dc.t = 0, dc.from[0] = dc.x, dc.from[1] = dc.y, dc.from[2] = dc.d;
    } else if (dc.phase == DC_RISE) { /* up to you, to the middle, edges square: easy to read */
        dc.t = fminf(1, dc.t + dt / 0.8f);
        float e = dc.t * dc.t * (3 - 2 * dc.t);
        dc.x = dc.from[0] * (1 - e), dc.y = dc.from[1] * (1 - e), dc.d = dc.from[2] + (D_SHOW - dc.from[2]) * e;
        dc_straighten(fminf(1, dt * 6));
        if (dc.t >= 1) dc.phase = DC_SHOW;
        moved = 1, dc.dirty = true; /* it grows */
    }
    if (moved || dc.dirty) dc_show();
}

static bool dc_button(int id) { if (id != HEART_BTN_PWR) return false; dc_throw(0, 0); return true; }
static void dc_close(void) { if (dc.timer) lv_timer_delete(dc.timer), dc.timer = NULL; }

static void dc_open(lv_obj_t *scr)
{
    lv_draw_buf_t *buf = dc.buf;
    memset(&dc, 0, sizeof dc);
    dc.buf = buf ? buf : lv_draw_buf_create(DIE_IMG, DIE_IMG, LV_COLOR_FORMAT_ARGB8888, 0);
    lv_draw_buf_clear(dc.buf, NULL);
    dc.ext = DIE_IMG / 2;
    /* the cup, drawn once into the screen's background: the floor lit a little, the wall darkening up to the rim
       (dithered so the dark steps do not band; big circles as objects cost the board ~20 ms a frame under the die) */
    static lv_draw_buf_t *cup;
    static uint32_t cup_for = 0xFFFFFFFF;
    if (!cup) cup = lv_draw_buf_create(SCR, SCR, LV_COLOR_FORMAT_RGB565, 0);
    if (cup_for != (th->bg ^ th->panel << 1)) {
        cup_for = th->bg ^ th->panel << 1;
        static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        uint16_t *px = (uint16_t *)cup->data;
        uint32_t stride = cup->header.stride / 2;
        for (int y = 0; y < SCR; y++)
            for (int x = 0; x < SCR; x++) {
                float r = hypotf(x + 0.5f - SCR / 2.0f, y + 0.5f - SCR / 2.0f), t = fmaxf(0, fminf(1, (r - 150) / 83));
                t = powf(t, 0.7f);
                uint32_t q[3]; /* 5 bits a channel, green too: its sixth bit alone tints the dark greys green */
                for (int k = 0; k < 3; k++) {
                    float v = ((th->panel >> (16 - k * 8)) & 255) * (1 - t) + ((th->bg >> (16 - k * 8)) & 255) * t + bayer[y & 3][x & 3] / 2.0f;
                    q[k] = (uint32_t)fminf(255, v) >> 3;
                }
                px[y * stride + x] = (uint16_t)(q[0] << 11 | (q[1] << 1 | q[1] >> 4) << 5 | q[2]);
            }
    }
    lv_obj_set_style_bg_image_src(scr, cup, 0);
    dc.shadow = th_box(scr, 0, 0, 10, 10, LV_RADIUS_CIRCLE, 0x000000);
    for (int i = 0; i < 3; i++) dc.R[i][i] = 1;
    /* it starts up near you, showing a random face square on */
    for (int i = 0; i < 4; i++) {
        float ax = lv_rand(0, 1000) / 1000.0f, ay = lv_rand(0, 1000) / 1000.0f, l = sqrtf(ax * ax + ay * ay + 0.25f);
        dc_rotate(ax / l, ay / l, 0.5f / l, lv_rand(0, 6283) / 1000.0f);
    }
    for (int i = 0; i < 40 && dc_square(1) > 0.001f; i++) {}
    for (int i = 0; i < 40; i++) dc_straighten(1);
    dc.d = D_SHOW, dc.phase = DC_SHOW, dc.dirty = true;
    dc.img = lv_image_create(scr);
    lv_image_set_src(dc.img, dc.buf);
    lv_image_set_inner_align(dc.img, LV_IMAGE_ALIGN_CENTER);
    dc_show();
    dc.timer = lv_timer_create(dc_step, 16, NULL);
}

/* ================= maze: tilt the ball from the top left corner to the mark in the bottom right ====== */
/* Four sizes, each solved maze leads to a bigger one; the top button deals a new one. The walls are one A8 image in
   the theme's ink, drawn once a maze; the ball and the mark are small objects. The physics is ui/maze.c. */

#define MZ_SIDE 308                /* the maze's square, centred: its corners stay inside the round glass */
#define MZ_IMG (MZ_SIDE + 12)      /* the walls' image, with room for their thickness round the edge */
#define MZ_PUSH 1100               /* px/s^2 for a tilt of 1 g */
static const int mz_sizes[] = {6, 8, 10, 12};
static struct {
    maze_t m;
    lv_obj_t *walls, *ball, *goal, *label, *foot;
    lv_timer_t *timer;
    float bx, by, gx, gy, next_in; /* the hand's usual pose, the push now; next_in > 0: solved, the next one comes */
    bool calibrated;
    int level, solved;
    uint32_t last;
} mz;
static lv_draw_buf_t *mz_buf; /* kept between games: one allocation */

static float mz_cover(float a0, float a1, int p) { return fmaxf(0, fminf(a1, p + 1.0f) - fmaxf(a0, (float)p)); } /* of pixel p */

static void mz_fill(float x0, float y0, float x1, float y1) /* a rectangle, its edges antialiased, image px */
{
    uint8_t *px = mz_buf->data;
    int stride = (int)mz_buf->header.stride;
    for (int y = (int)fmaxf(0, floorf(y0)); y < (int)fminf(MZ_IMG, ceilf(y1)); y++) {
        float cy = mz_cover(y0, y1, y);
        for (int x = (int)fmaxf(0, floorf(x0)); x < (int)fminf(MZ_IMG, ceilf(x1)); x++) {
            int a = px[y * stride + x] + (int)(255 * cy * mz_cover(x0, x1, x) + 0.5f);
            px[y * stride + x] = (uint8_t)(a > 255 ? 255 : a);
        }
    }
}

static void mz_draw(void)
{
    static float r[MAZE_MAX * MAZE_MAX * 2 + MAZE_MAX * 2][4];
    lv_draw_buf_clear(mz_buf, NULL);
    int n = maze_rects(&mz.m, r, sizeof r / sizeof r[0]);
    const float o = (MZ_IMG - MZ_SIDE) / 2.0f; /* the maze's corner in the image */
    for (int k = 0; k < n; k++) {
        float x0 = r[k][0] + o, y0 = r[k][1] + o, x1 = r[k][2] + o, y1 = r[k][3] + o;
        /* a wall is a row of square cells, crisp, on whole pixels */
        int q = (int)mz.m.t + 2, along = x1 - x0 > y1 - y0;
        float len = along ? x1 - x0 : y1 - y0;
        int cnt = (int)((len - q) / (q + 3)) + 1;
        float gap = cnt > 1 ? (len - q) / (cnt - 1) : 0;
        for (int i = 0; i < cnt; i++) {
            float a = (along ? x0 : y0) + i * gap, b = (along ? (y0 + y1) : (x0 + x1)) / 2 - q / 2.0f;
            float cx = roundf(along ? a : b), cy = roundf(along ? b : a);
            mz_fill(cx, cy, cx + q, cy + q);
        }
    }
    lv_obj_invalidate(mz.walls);
}

static void mz_place(lv_obj_t *o, float x, float y) /* centre an object on a maze point */
{
    lv_obj_set_pos(o, (int32_t)lroundf((SCR - MZ_SIDE) / 2 + x) - lv_obj_get_width(o) / 2,
                   (int32_t)lroundf((SCR - MZ_SIDE) / 2 + y) - lv_obj_get_height(o) / 2);
}

static void mz_new(void)
{
    maze_new(&mz.m, mz_sizes[mz.level], MZ_SIDE, lv_rand(1, 0x7FFFFFFF));
    mz.next_in = 0;
    mz_draw();
    int d = (int)(mz.m.r * 2), g = (int)(mz.m.c * 0.44f);
    lv_obj_set_size(mz.ball, d, d);
    lv_obj_set_size(mz.goal, g, g);
    mz_place(mz.goal, (mz.m.n - 0.5f) * mz.m.c, (mz.m.n - 0.5f) * mz.m.c);
    mz_place(mz.ball, mz.m.x, mz.m.y);
    char s[48];
    snprintf(s, sizeof s, "уровень %d/4", mz.level + 1);
    lv_label_set_text(mz.foot, th_label(s));
}

static void mz_tick(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(mz.last) / 1000.0f, 0.05f); /* never more than half a cell a frame: see maze_test */
    mz.last = lv_tick_get();
    if (mz.next_in > 0) { /* solved: a moment to see it, then a bigger one */
        if ((mz.next_in -= dt) <= 0) mz.level = mz.level + 1 < 4 ? mz.level + 1 : 3, mz_new();
        return;
    }
    maze_step(&mz.m, mz.gx * MZ_PUSH, mz.gy * MZ_PUSH, dt);
    mz_place(mz.ball, mz.m.x, mz.m.y);
    if (maze_done(&mz.m)) {
        mz.solved++, mz.next_in = 0.8f;
        voice_say(VOICE_HAPPY);
    }
}

static void mz_imu(float ax, float ay, float az, float dt)
{
    (void)az;
    if (!mz.calibrated) mz.bx = ax, mz.by = ay, mz.calibrated = true;
    float k = 1 - expf(-dt / 6.0f); /* slowly follow the way the keychain is held, as the ball game does */
    mz.bx += (ax - mz.bx) * k, mz.by += (ay - mz.by) * k;
    mz.gx = -(ax - mz.bx), mz.gy = ay - mz.by; /* downhill on the screen */
}

static bool mz_button(int id) /* top: another maze of this size */
{
    if (id != HEART_BTN_PWR) return false;
    mz_new();
    return true;
}

static void mz_open(lv_obj_t *scr)
{
    int level = mz.level, solved = mz.solved;
    memset(&mz, 0, sizeof mz);
    mz.level = level, mz.solved = solved;
    if (!mz_buf) mz_buf = lv_draw_buf_create(MZ_IMG, MZ_IMG, LV_COLOR_FORMAT_A8, 0);
    LV_ASSERT_MALLOC(mz_buf);
    mz.walls = lv_image_create(scr);
    lv_image_set_src(mz.walls, mz_buf);
    lv_obj_set_pos(mz.walls, (SCR - MZ_IMG) / 2, (SCR - MZ_IMG) / 2);
    lv_obj_set_style_image_recolor(mz.walls, lv_color_hex(th->dim), 0);
    lv_obj_set_style_image_recolor_opa(mz.walls, LV_OPA_COVER, 0);
    mz.label = th_header(scr, "лабиринт", 40);
    mz.foot = th_footer(scr, "", 404);
    mz.goal = th_cursor(scr, 12, 12, th->accent); /* a blinking block, sized per maze below */
    mz.ball = th_box(scr, 0, 0, 10, 10, 0, th->text);
    lv_obj_remove_flag(mz.ball, LV_OBJ_FLAG_CLICKABLE);
    mz_new();
    mz.last = lv_tick_get();
    mz.timer = lv_timer_create(mz_tick, 16, NULL);
}

static void mz_close(void)
{
    lv_timer_delete(mz.timer);
    if (mz.solved) heart_game(HEART_GAME_WON); /* the reactor glows for the solved mazes */
}

/* ================= the list: the first five are the menu ================= */

const app_t apps[] = {
    {.id = "clock", .name = "Часы", .icon = ICON_CLOCK, .color = 0x22D3FF, .open = clock_open, .close = clock_close,
     .button = clock_button},
    {.id = "noise", .name = "Шумомер", .icon = ICON_NOISE, .color = 0x35E0B0, .open = nz_open, .close = nz_close, .awake = true},
    {.id = "timer", .name = "Таймер", .icon = ICON_TIMER, .color = 0xFFB340, .open = timer_open, .close = timer_close,
     .button = timer_button},
    {.id = "stopwatch", .name = "Секундомер", .icon = ICON_STOPWATCH, .color = 0xFF7A6E, .open = sw_open, .close = sw_close,
     .button = sw_button},
    {.id = "chat", .name = "Джарвис", .icon = ICON_CHAT, .color = 0x22D3EE, .open = chat_open,
     .close = chat_close, .awake = true},
    {.id = "games", .name = "Игры", .icon = ICON_GAME, .color = 0x9A6BFF, .open = games_open},
    /* the games, listed by "Игры" and not in the menu */
    {.id = "ball", .name = "Шарик", .icon = ICON_GAME, .open = game_open, .close = game_close, .imu = game_imu,
     .button = game_button, .group = "games"},
    {.id = "xo", .name = "Крестики-нолики", .icon = ICON_XO, .open = xo_open, .close = xo_close, .group = "games"},
    {.id = "eight", .name = "Шар-восьмёрка", .icon = ICON_EIGHT, .open = e8_open, .close = e8_close, .imu = e8_imu,
     .button = e8_button, .group = "games"},
    {.id = "coin", .name = "Монетка", .icon = ICON_COIN, .open = cn_open, .close = cn_close, .imu = cn_imu,
     .button = cn_button, .group = "games"},
    {.id = "dice", .name = "Кубик", .icon = ICON_DICE, .open = dc_open, .close = dc_close, .imu = dc_imu,
     .button = dc_button, .group = "games"},
    {.id = "maze", .name = "Лабиринт", .icon = ICON_MAZE, .open = mz_open, .close = mz_close, .imu = mz_imu,
     .button = mz_button, .group = "games"},
};
const int app_total = sizeof apps / sizeof apps[0];
const int app_count = 6; /* the games above are not in the menu */

void apps_init(void) { lv_timer_create(timer_watch, 250, NULL); }
