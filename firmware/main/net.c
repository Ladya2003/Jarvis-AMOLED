/* The net glue: Wi-Fi (station with a setup-AP fallback), a small HTTP server that both
   provisions the credentials and drives the chat from a phone page (embedded, page.html),
   SNTP for the wall clock, and the GLM round trip over TLS. The UI reads ui/net.h; nothing
   here touches LVGL — the shared state is a message ring and a time flag behind a mutex. */
#include "net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

#define GLM_URL "https://api.z.ai/api/paas/v4/chat/completions"

static const char *TAG = "net";
#define CH_RING 10    /* the ring that ui/chat.c mirrors on the screen */
#define CH_TEXT 600   /* one message's cap */
#define CH_CTX 8      /* how many of the last messages go back to the model */

typedef enum { ROLE_USER = 0, ROLE_JARVIS = 1 } role_t;

static net_state_t s_state = NET_OFF;
static char s_ip[16] = "0.0.0.0", s_hint[96];
static char s_ssid[33], s_pass[64], s_key[128], s_model[32], s_tz[32];
static bool s_active;                       /* the chat app is open: keep the link up */
static int s_tries;                         /* station connect attempts for this run */
static SemaphoreHandle_t s_lock;
static esp_netif_t *s_sta_if, *s_ap_if;
static httpd_handle_t s_http;
static esp_timer_handle_t s_slow;           /* the 1 s housekeeping and delayed jobs */
static int64_t s_off_at;                    /* the user closed the chat: drop Wi-Fi after a grace */
static volatile int64_t s_time;             /* fresh NTP local time, 0 until it lands */
static volatile bool s_time_fresh, s_reboot_at_config;

static char s_ring[CH_RING][CH_TEXT];
static uint8_t s_role[CH_RING];
static int s_head;                          /* next slot to write */
static volatile int s_seen;                 /* messages ever pushed */

/* ---------- the message ring ---------- */

static void ring_push(int role, const char *text)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(s_ring[s_head], CH_TEXT, "%s", text);
    s_role[s_head] = (uint8_t)role;
    s_head = (s_head + 1) % CH_RING;
    s_seen++;
    xSemaphoreGive(s_lock);
}

int net_seen(void) { return s_seen; }

bool net_msg(int i, int *role, char *out, int cap)
{
    if (i < 0 || i >= s_seen) return false;
    int slot = i % CH_RING, age = s_seen - i;
    if (age > CH_RING) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *role = s_role[slot];
    snprintf(out, cap, "%s", s_ring[slot]);
    xSemaphoreGive(s_lock);
    return true;
}

/* ---------- the GLM round trip ---------- */

static const char *SYSTEM_PROMPT =
    "Ты — Джарвис, голосовой ИИ-ассистент в носимом браслете своего хозяина. Отвечай по-русски, "
    "дружелюбно и по делу, в стиле Джарвиса Старка. Кратко: 1–3 предложения, без markdown и списков.";

static char *read_all(esp_http_client_handle_t c, int *out_len) /* the whole body, capped */
{
    int cap = 24576, total = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    int n;
    while ((n = esp_http_client_read(c, buf + total, cap - total - 1)) > 0) {
        total += n;
        if (total >= cap - 1) break;
    }
    buf[total] = 0;
    *out_len = total;
    return buf;
}

static bool glm_ask(char *reply, int cap) /* the last ring messages go to the model */
{
    cJSON *root = cJSON_CreateObject(), *msgs = cJSON_CreateArray();
    cJSON_AddStringToObject(root, "model", s_model[0] ? s_model : "glm-4.5-flash");
    cJSON_AddNumberToObject(root, "max_tokens", 512);
    cJSON_AddNumberToObject(root, "temperature", 0.7);
    cJSON *think = cJSON_CreateObject();
    cJSON_AddStringToObject(think, "type", "disabled"); /* no reasoning: the watch wants speed */
    cJSON_AddItemToObject(root, "thinking", think);
    cJSON_AddItemToObject(root, "messages", msgs);
    cJSON *sys = cJSON_CreateObject();
    cJSON_AddStringToObject(sys, "role", "system"), cJSON_AddStringToObject(sys, "content", SYSTEM_PROMPT);
    cJSON_AddItemToArray(msgs, sys);
    int from = s_seen > CH_CTX ? s_seen - CH_CTX : 0;
    for (int i = from; i < s_seen; i++) {
        int role; char text[CH_TEXT];
        if (!net_msg(i, &role, text, sizeof text)) continue;
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role", role == ROLE_USER ? "user" : "assistant");
        cJSON_AddStringToObject(m, "content", text);
        cJSON_AddItemToArray(msgs, m);
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) {
        snprintf(reply, cap, "не собрали запрос к базе");
        return false;
    }

    esp_http_client_config_t cfg = {
        .url = GLM_URL, .method = HTTP_METHOD_POST, .timeout_ms = 25000,
        .buffer_size = 2048, .buffer_size_tx = 1024, .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        free(body);
        snprintf(reply, cap, "нет памяти под запрос");
        return false;
    }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    char auth[160];
    snprintf(auth, sizeof auth, "Bearer %s", s_key);
    esp_http_client_set_header(c, "Authorization", auth);
    esp_http_client_set_post_field(c, body, strlen(body));
    ESP_LOGI(TAG, "glm: request out (%d bytes body)", (int)strlen(body));
    esp_err_t e = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    ESP_LOGI(TAG, "glm: perform err=0x%x status=%d", e, status);
    int rlen;
    char *resp = e == ESP_OK ? read_all(c, &rlen) : NULL;
    esp_http_client_cleanup(c);
    free(body);
    if (e != ESP_OK || !resp) {
        snprintf(reply, cap, "связь с базой потеряна");
        return false;
    }
    cJSON *ans = cJSON_Parse(resp);
    free(resp);
    if (!ans) {
        snprintf(reply, cap, "база ответила мусором (HTTP %d)", status);
        return false;
    }
    const cJSON *err = cJSON_GetObjectItem(ans, "error");
    const cJSON *content = NULL, *choices = cJSON_GetObjectItem(ans, "choices");
    if (cJSON_IsArray(choices) && cJSON_GetArraySize(choices) > 0) {
        const cJSON *msg = cJSON_GetObjectItem(cJSON_GetArrayItem(choices, 0), "message");
        content = cJSON_GetObjectItem(msg, "content");
    }
    bool ok = false;
    ESP_LOGI(TAG, "glm: http %d", status);
    if (cJSON_IsString(content) && content->valuestring[0]) {
        snprintf(reply, cap, "%s", content->valuestring);
        ok = true;
    } else if (cJSON_IsObject(err)) {
        const cJSON *msg = cJSON_GetObjectItem(err, "message");
        snprintf(reply, cap, "база отказала: %s", cJSON_IsString(msg) ? msg->valuestring : "нет доступа");
    } else {
        snprintf(reply, cap, "пустой ответ базы (HTTP %d)", status);
    }
    cJSON_Delete(ans);
    return ok;
}

/* ---------- the phone page and the api ---------- */

extern const uint8_t page_html_start[] asm("_binary_page_html_start");
extern const uint8_t page_html_end[] asm("_binary_page_html_end");

static esp_err_t h_page(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_send(r, (const char *)page_html_start, page_html_end - page_html_start);
    return ESP_OK;
}

static esp_err_t h_status(httpd_req_t *r)
{
    char out[256];
    snprintf(out, sizeof out,
             "{\"state\":%d,\"ip\":\"%s\",\"ssid\":%s,\"ssid_str\":\"%s\",\"key\":%s,\"model\":\"%s\",\"tz\":\"%s\"}",
             s_state, s_ip, s_ssid[0] ? "true" : "false", s_ssid, s_key[0] ? "true" : "false",
             s_model[0] ? s_model : "glm-4.5-flash", s_tz[0] ? s_tz : "MSK-3");
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_sendstr(r, out);
    return ESP_OK;
}

static esp_err_t h_history(httpd_req_t *r)
{
    cJSON *root = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(root, "msgs");
    int from = s_seen > CH_RING ? s_seen - CH_RING : 0;
    for (int i = from; i < s_seen; i++) {
        int role; char text[CH_TEXT];
        if (!net_msg(i, &role, text, sizeof text)) continue;
        cJSON *m = cJSON_CreateObject();
        cJSON_AddNumberToObject(m, "r", role);
        cJSON_AddStringToObject(m, "t", text);
        cJSON_AddItemToArray(arr, m);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_sendstr(r, out ? out : "{}");
    free(out);
    return ESP_OK;
}

static esp_err_t h_chat(httpd_req_t *r) /* blocking: STT-less phase, the worker thread may wait */
{
    char buf[1400] = {0};
    int n = httpd_req_recv(r, buf, sizeof buf - 1);
    if (n <= 0) {
        httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_OK;
    }
    buf[n] = 0;
    cJSON *in = cJSON_Parse(buf);
    const cJSON *text = in ? cJSON_GetObjectItem(in, "text") : NULL;
    if (!cJSON_IsString(text) || !text->valuestring[0] || strlen(text->valuestring) > 800) {
        cJSON_Delete(in);
        httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "need {\"text\"}");
        return ESP_OK;
    }
    char *user = strdup(text->valuestring);
    cJSON_Delete(in);
    ring_push(ROLE_USER, user);
    free(user);

    char reply[CH_TEXT];
    glm_ask(reply, sizeof reply);
    ring_push(ROLE_JARVIS, reply);

    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "reply", reply);
    char *body = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_sendstr(r, body ? body : "{}");
    free(body);
    return ESP_OK;
}

static esp_err_t h_config(httpd_req_t *r)
{
    char buf[1200] = {0};
    int n = httpd_req_recv(r, buf, sizeof buf - 1);
    if (n <= 0) {
        httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_OK;
    }
    buf[n] = 0;
    cJSON *in = cJSON_Parse(buf);
    if (!in) {
        httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_OK;
    }
    const char *fields[] = {"ssid", "pass", "key", "model", "tz"};
    char *vals[5] = {s_ssid, s_pass, s_key, s_model, s_tz};
    int caps[5] = {33, 64, 128, 32, 32};
    nvs_handle_t h;
    bool any = false;
    if (nvs_open("net", NVS_READWRITE, &h) == ESP_OK) {
        for (int i = 0; i < 5; i++) {
            const cJSON *v = cJSON_GetObjectItem(in, fields[i]);
            if (cJSON_IsString(v) && strlen(v->valuestring) < caps[i]) {
                snprintf(vals[i], caps[i], "%s", v->valuestring);
                nvs_set_str(h, fields[i], vals[i]);
                any = true;
            }
        }
        nvs_commit(h);
        nvs_close(h);
    }
    cJSON_Delete(in);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    ESP_LOGI(TAG, "config: ssid=%s pass=%s key=%s model=%s tz=%s",
             s_ssid[0] ? s_ssid : "-", s_pass[0] ? "***" : "-", s_key[0] ? "yes" : "-",
             s_model[0] ? s_model : "-", s_tz[0] ? s_tz : "-");
    if (!any) {
        httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "nothing valid");
        return ESP_OK;
    }
    if (any) ESP_LOGI(TAG, "config saved, restarting");
    s_reboot_at_config = true; /* the cleanest way onto the new credentials */
    httpd_resp_sendstr(r, "{\"ok\":true,\"reboot\":true}");
    return ESP_OK;
}

static void server_start(void)
{
    if (s_http) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 16384; /* the GLM round trip with TLS runs on this stack */
    cfg.max_uri_handlers = 8;
    if (httpd_start(&s_http, &cfg) == ESP_OK) {
        httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = h_page};
        httpd_uri_t status = {.uri = "/api/status", .method = HTTP_GET, .handler = h_status};
        httpd_uri_t history = {.uri = "/api/history", .method = HTTP_GET, .handler = h_history};
        httpd_uri_t chat = {.uri = "/api/chat", .method = HTTP_POST, .handler = h_chat};
        httpd_uri_t conf = {.uri = "/api/config", .method = HTTP_POST, .handler = h_config};
        httpd_register_uri_handler(s_http, &page);
        httpd_register_uri_handler(s_http, &status);
        httpd_register_uri_handler(s_http, &history);
        httpd_register_uri_handler(s_http, &chat);
        httpd_register_uri_handler(s_http, &conf);
    }
}

static void server_stop(void)
{
    if (s_http) httpd_stop(s_http);
    s_http = NULL;
}

/* ---------- SNTP ---------- */

static void time_sync_cb(struct timeval *tv) /* lwip thread: only touch plain data */
{
    time_t unix_s = tv->tv_sec;
    struct tm loc, gm;
    localtime_r(&unix_s, &loc);
    gmtime_r(&unix_s, &gm);
    /* this newlib has no tm_gmtoff: the offset from the minute-of-day difference (no-DST zones) */
    int diff = (loc.tm_hour * 60 + loc.tm_min) - (gm.tm_hour * 60 + gm.tm_min);
    if (diff <= -12 * 60) diff += 24 * 60;
    if (diff > 12 * 60) diff -= 24 * 60;
    s_time = unix_s + diff * 60; /* the shell keeps local wall time (manual setting does too) */
    s_time_fresh = true;
}

static void sntp_start(void)
{
    setenv("TZ", s_tz[0] ? s_tz : "MSK-3", 1);
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = time_sync_cb;
    esp_netif_sntp_init(&cfg);
}

static void sntp_stop(void)
{
    esp_netif_sntp_deinit();
    s_time_fresh = false;
}

/* ---------- Wi-Fi ---------- */

static void wifi_down(void)
{
    server_stop();
    if (s_state == NET_CONNECTED) sntp_stop();
    esp_wifi_stop();
    s_state = NET_OFF;
    snprintf(s_ip, sizeof s_ip, "0.0.0.0");
}

static void wifi_up_sta(void)
{
    wifi_down();
    if (!s_sta_if) s_sta_if = esp_netif_create_default_wifi_sta();
    wifi_config_t wc = {0};
    memcpy(wc.sta.ssid, s_ssid, strnlen(s_ssid, sizeof wc.sta.ssid)); /* the field caps at 32 bytes */
    memcpy(wc.sta.password, s_pass, strnlen(s_pass, sizeof wc.sta.password));
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    s_state = NET_CONNECTING;
    ESP_LOGI(TAG, "sta: connecting to %s", s_ssid);
    s_tries = 0;
    snprintf(s_hint, sizeof s_hint, "подключаюсь к %s…", s_ssid);
}

static void wifi_up_ap(void)
{
    wifi_down();
    if (!s_ap_if) s_ap_if = esp_netif_create_default_wifi_ap();
    wifi_config_t wc = {
        .ap = {.ssid = "JARVIS", .password = "", .channel = 1, .max_connection = 4,
               .authmode = WIFI_AUTH_OPEN, .ssid_len = 6},
    };
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &wc);
    esp_wifi_start();
    server_start(); /* the setup page lives here until the station connects */
    ESP_LOGI(TAG, "ap: setup network up");
    s_state = NET_AP;
    snprintf(s_ip, sizeof s_ip, "192.168.4.1");
    snprintf(s_hint, sizeof s_hint,
             s_ssid[0] ? "не подключилось — Wi-Fi «JARVIS», затем http://192.168.4.1"
                       : "настройка: Wi-Fi «JARVIS», затем http://192.168.4.1");
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        s_tries = 0;
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        server_stop();
        if (s_state == NET_CONNECTED) sntp_stop();
        ESP_LOGW(TAG, "disconnected (try %d)", s_tries + 1);
        if (s_active && s_tries < 4) {
            s_tries++;
            esp_wifi_connect(); /* the event loop retries; a wrong password exhausts the budget */
        } else {
            wifi_up_ap();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&e->ip_info.ip));
        ESP_LOGI(TAG, "connected, ip %s", s_ip);
        s_state = NET_CONNECTED;
        snprintf(s_hint, sizeof s_hint, "готов — с телефона открой http://%s", s_ip);
        esp_wifi_set_ps(WIFI_PS_NONE); /* the round trip wants snappy airtime */
        server_start();
        sntp_start();
    }
}

/* ---------- the 1 s housekeeping ---------- */

static void slow_cb(void *arg)
{
    (void)arg;
    if (s_reboot_at_config) { /* the page already got its answer */
        s_reboot_at_config = false;
        esp_restart();
    }
    if (s_active) return;
    /* the chat is closed: a grace period, then the radios go dark */
    bool holding = s_state == NET_CONNECTED || s_state == NET_CONNECTING;
    if (holding && s_off_at && esp_timer_get_time() >= s_off_at) wifi_down();
}

/* ---------- the ui api ---------- */

net_state_t net_state(void) { return s_state; }
const char *net_ip(void) { return s_ip; }
const char *net_hint(void) { return s_hint; }

bool net_time_ready(void) { return s_time_fresh; }

int64_t net_take_time(void)
{
    s_time_fresh = false;
    return s_time;
}

void net_set_active(bool on)
{
    if (on == s_active) return;
    s_active = on;
    if (on) {
        s_off_at = 0;
        if (s_state == NET_OFF || s_state == NET_ERROR || s_state == NET_AP) {
            if (s_ssid[0]) wifi_up_sta();
            else wifi_up_ap();
        }
    } else {
        s_off_at = esp_timer_get_time() + 60LL * 1000000; /* a minute of grace: let NTP land */
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    }
}

void net_start(void)
{
    static bool done;
    if (done) return;
    done = true;
    s_lock = xSemaphoreCreateMutex();

    nvs_handle_t h;
    if (nvs_open("net", NVS_READONLY, &h) == ESP_OK) {
        size_t len;
        const char *fields[] = {"ssid", "pass", "key", "model", "tz"};
        char *vals[5] = {s_ssid, s_pass, s_key, s_model, s_tz};
        int caps[5] = {33, 64, 128, 32, 32};
        for (int i = 0; i < 5; i++) {
            len = caps[i];
            if (nvs_get_str(h, fields[i], vals[i], &len) != ESP_OK) vals[i][0] = 0;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "boot creds: ssid=%s key=%s", s_ssid[0] ? s_ssid : "-", s_key[0] ? "yes" : "-");

    esp_event_loop_create_default();
    esp_netif_init();
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&wc);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL, NULL);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);

    esp_timer_create_args_t ta = {.callback = slow_cb, .name = "net"};
    esp_timer_create(&ta, &s_slow);
    esp_timer_start_periodic(s_slow, 1000000);
}
