/* The chat screen: the conversation mirrors the ring ui/net.c fills from the phone page,
   the link status sits on top and a QR leads to the page. Input lives on the phone in this
   phase; the watch is the display (and the tick when an answer lands). */
#include "chat.h"
#include "net.h"
#include "theme.h"
#include "voice.h"
#include <stdio.h>
#include <string.h>

#define SCR 466

static lv_obj_t *s_list, *s_status, *s_scr;
static lv_timer_t *s_timer;
static int s_shown = -1;
static char s_url[48]; /* the page address of the current state ("http://192.168.4.1" for the AP) */

#ifdef CONFIG_LV_USE_QRCODE
static lv_obj_t *s_qr;
static char s_qr_url[48];
#endif

static void row_add(lv_obj_t *parent, int role, const char *text)
{
    lv_obj_t *who = lv_label_create(parent);
    lv_label_set_text(who, th_label(role ? "джарвис" : "ты"));
    lv_obj_set_style_text_font(who, th->tiny_bold, 0);
    lv_obj_set_style_text_color(who, lv_color_hex(role ? th->accent : th->dim), 0);

    lv_obj_t *body = lv_label_create(parent);
    lv_label_set_text(body, text);
    lv_obj_set_style_text_font(body, th->tiny, 0);
    lv_obj_set_style_text_color(body, lv_color_hex(th->text), 0);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, 384);
}

static void list_rebuild(void)
{
    lv_obj_clean(s_list);
    int seen = net_seen();
    for (int i = 0; i < seen; i++) {
        int role; char text[600];
        if (net_msg(i, &role, text, sizeof text)) row_add(s_list, role, text);
    }
    lv_obj_scroll_to_y(s_list, LV_COORD_MAX, LV_ANIM_OFF); /* the newest is what matters */
}

static void tick(lv_timer_t *t)
{
    (void)t;
    const char *st;
    static char buf[72];
    switch (net_state()) {
    case NET_OFF: st = "Wi-Fi выключен"; s_url[0] = 0; break;
    case NET_AP: case NET_ERROR: st = net_hint(); snprintf(s_url, sizeof s_url, "http://192.168.4.1"); break;
    case NET_CONNECTING: st = "подключаюсь…"; s_url[0] = 0; break;
    default:
        snprintf(s_url, sizeof s_url, "http://%s", net_ip());
        snprintf(buf, sizeof buf, "с телефона открой %s", s_url);
        st = buf;
    }
    lv_label_set_text(s_status, st);

    int seen = net_seen();
    if (seen != s_shown) {
        bool grew = seen > s_shown;
        s_shown = seen;
        list_rebuild();
        if (grew) voice_say(VOICE_TICK); /* an answer landed: one quiet tick */
    }

#ifdef CONFIG_LV_USE_QRCODE
    const char *url = s_url[0] ? s_url : NULL;
    if (strcmp(url ? url : "", s_qr_url) != 0) { /* the target changed: redraw or hide */
        snprintf(s_qr_url, sizeof s_qr_url, "%s", url ? url : "");
        if (url) {
            if (!s_qr) {
                s_qr = lv_qrcode_create(s_scr); /* lv_scr_act() may still be the menu here */
                lv_qrcode_set_size(s_qr, 190);
                lv_qrcode_set_dark_color(s_qr, lv_color_hex(0x04222e));
                lv_qrcode_set_light_color(s_qr, lv_color_hex(0xdff6ff));
                lv_obj_align(s_qr, LV_ALIGN_CENTER, 0, -6);
            }
            lv_qrcode_update(s_qr, url, strlen(url));
            lv_obj_clear_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
        } else if (s_qr) {
            lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
        }
    }
#endif
}

void chat_open(lv_obj_t *scr)
{
    net_set_active(true);
    s_scr = scr;
    s_shown = -1; /* force one rebuild when the first poll lands */

    lv_obj_t *head = lv_label_create(scr);
    lv_label_set_text(head, th_label("джарвис // чат"));
    lv_obj_set_style_text_font(head, th->small, 0);
    lv_obj_set_style_text_color(head, lv_color_hex(th->accent), 0);
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 12);

    s_status = lv_label_create(scr);
    lv_obj_set_style_text_font(s_status, th->tiny, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(th->dim), 0);
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_status, 400);
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);

    s_list = lv_obj_create(scr);
    lv_obj_set_size(s_list, 420, 310);
    lv_obj_align(s_list, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_list, 12, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);

#ifdef CONFIG_LV_USE_QRCODE
    s_qr = NULL, s_qr_url[0] = 0;
#endif
    s_timer = lv_timer_create(tick, 500, NULL);
    tick(NULL); /* the first paint without waiting a second */
}

void chat_close(void)
{
    net_set_active(false);
    if (s_timer) lv_timer_del(s_timer);
    s_timer = NULL;
#ifdef CONFIG_LV_USE_QRCODE
    s_qr = NULL; /* the qr lives on the app screen, which dies with it */
    s_qr_url[0] = 0;
#endif
}
