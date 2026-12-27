/* JARVIS firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.
   The UI (ui/) is the arc-reactor heart, the menu wheel and the apps; this file only wires
   the board to it: the CO5300 QSPI panel with its TE sync, the CST9217 touch, the QMI8658
   accelerometer, the AXP2101 power manager, the ES8311/ES7210 audio, and the wall clock
   (the time the firmware was built at first boot, set by hand in the clock app, kept in NVS). */
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_ops.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <string.h>
#include <stdio.h>
#include "heart.h"
#include "reactor.h"
#include "shell.h"
#include "theme.h"
#include "mic.h"
#include "net.h"
#include "voice.h"

static const char *TAG = "jarvis";

#define BOOT_GPIO GPIO_NUM_0

/* ---------- the wall clock: build time first, then by hand, kept in NVS ----------
   No phone to sync with: at first boot the clock starts at the moment this firmware was
   built (the compiler's __DATE__ __TIME__), the clock app's dial sets it by hand, and the
   current time is saved to NVS every few minutes so a reboot loses at most that much. */
static int64_t clock_base; /* unix seconds (local wall time) at boot */
static int64_t build_epoch(void)
{
    static const char *const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char m[4] = {0, 0, 0, 0};
    int d = 0, y = 0, h = 0, mi = 0, se = 0;
    if (sscanf(__DATE__, "%3s %d %d", m, &d, &y) != 3) return 1735689600; /* 2025-01-01 */
    sscanf(__TIME__, "%d:%d:%d", &h, &mi, &se);
    int im = 0;
    while (im < 12 && strcmp(m, mon[im])) im++;
    if (im >= 12) return 1735689600;
    y -= im <= 1; /* days from 1970-01-01, Hinnant's civil calendar */
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (im + 1 + (im + 1 > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468 + ((int64_t)h * 3600 + mi * 60 + se);
}

static int64_t uptime_s(void) { return esp_timer_get_time() / 1000000; }
static int64_t clock_now(void) { return clock_base + uptime_s(); }

static void clock_save_now(void)
{
    nvs_handle_t h;
    if (nvs_open("jarvis", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i64(h, "clock", clock_now());
        nvs_commit(h);
        nvs_close(h);
    }
}

static void clock_load(void)
{
    nvs_handle_t h;
    int64_t saved = 0;
    if (nvs_open("jarvis", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i64(h, "clock", &saved);
        nvs_close(h);
    }
    clock_base = saved > 1700000000 ? saved : build_epoch();
    ESP_LOGI(TAG, "clock: %lld (saved %lld, build %lld)", (long long)clock_now(), (long long)saved, (long long)build_epoch());
}

/* the clock app's dial: rebase the boot anchor, keep it, tell the shell its new now */
static void clock_set(int64_t unix_s)
{
    clock_base = unix_s - uptime_s();
    clock_save_now();
}

/* the panel's full brightness, % */
static int bright = 80;
static volatile bool bright_changed;

/* QMI8658 accelerometer: registers from the datasheet, see Pip-KeyPet */
#define QMI_WHO_AM_I 0x00 /* reads 0x05 */
#define QMI_CTRL1 0x02    /* 0x40: register auto-increment, little endian */
#define QMI_CTRL2 0x03    /* accel: bits 6..4 range (001 = ±4 g), bits 3..0 rate (0110 = ~117 Hz) */
#define QMI_CTRL3 0x04    /* gyro: bits 6..4 range (101 = ±512 deg/s), bits 3..0 rate, as the accel's */
#define QMI_CTRL7 0x08    /* bit 0: accel enable, bit 1: gyro enable */
#define QMI_AX_L 0x35     /* accel x, y, z, then gyro x, y, z (0x3B): 12 bytes, little endian */
#define QMI_LSB_PER_G 8192.0f
#define QMI_LSB_PER_DPS 64.0f /* at ±512 deg/s */
/* board axes -> device axes (x right, y toward the top of the screen, z out of the glass) */
static const struct { int src; float sign; } AXIS[3] = {{1, -1}, {0, 1}, {2, 1}};

static i2c_master_dev_handle_t qmi;

static esp_err_t qmi_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(qmi, buf, 2, 50);
}

static bool qmi_init(i2c_master_bus_handle_t bus)
{
    for (uint8_t addr = 0x6B; addr >= 0x6A; addr--) {
        if (i2c_master_probe(bus, addr, 20) != ESP_OK) continue;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000};
        ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &qmi));
        uint8_t reg = QMI_WHO_AM_I, id = 0;
        i2c_master_transmit_receive(qmi, &reg, 1, &id, 1, 50);
        ESP_LOGI(TAG, "QMI8658 at 0x%02X, WHO_AM_I=0x%02X (expect 0x05)", addr, id);
        return qmi_write(QMI_CTRL1, 0x40) == ESP_OK && qmi_write(QMI_CTRL2, 0x16) == ESP_OK &&
               qmi_write(QMI_CTRL3, 0x56) == ESP_OK && qmi_write(QMI_CTRL7, 0x03) == ESP_OK;
    }
    ESP_LOGW(TAG, "QMI8658 not found at 0x6A/0x6B, running without motion");
    return false;
}

static bool qmi_read(float a[3], float g[3]) /* accel in g, gyro in deg/s, both in device axes */
{
    uint8_t reg = QMI_AX_L, raw[12];
    if (i2c_master_transmit_receive(qmi, &reg, 1, raw, 12, 50) != ESP_OK) return false;
    float v[6];
    for (int i = 0; i < 6; i++) v[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / (i < 3 ? QMI_LSB_PER_G : QMI_LSB_PER_DPS);
    for (int i = 0; i < 3; i++) a[i] = AXIS[i].sign * v[AXIS[i].src], g[i] = AXIS[i].sign * v[3 + AXIS[i].src];
    return true;
}

/* ---------- AXP2101 power manager (0x34): battery gauge and the PWR key ---------- */
#define AXP_STATUS1 0x00      /* bit 5 VBUS good, bit 3 battery present */
#define AXP_STATUS2 0x01      /* bits 6..5: 01 charging */
#define AXP_GAUGE_CTRL 0x18   /* bit 3: fuel gauge on */
#define AXP_ADC_CTRL 0x30     /* bit 0: battery voltage ADC on */
#define AXP_IRQ_EN2 0x41      /* bit 3: PWR key short press */
#define AXP_IRQ_STATUS2 0x49  /* same bit, write 1 to clear */
#define AXP_BAT_PERCENT 0xA4
#define AXP_VBAT_H 0x34       /* battery voltage, mV: 6 bits here, 8 in the next register */
static i2c_master_dev_handle_t pmu;

static int pmu_get(uint8_t reg)
{
    uint8_t v;
    return i2c_master_transmit_receive(pmu, &reg, 1, &v, 1, 50) == ESP_OK ? v : -1;
}

static void pmu_set(uint8_t reg, uint8_t v)
{
    uint8_t buf[2] = {reg, v};
    i2c_master_transmit(pmu, buf, 2, 50);
}

static bool pmu_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x34, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bus, &cfg, &pmu) != ESP_OK) return false;
    int g = pmu_get(AXP_GAUGE_CTRL), adc = pmu_get(AXP_ADC_CTRL), irq = pmu_get(AXP_IRQ_EN2);
    if (g < 0) return false;
    pmu_set(AXP_GAUGE_CTRL, (uint8_t)(g | 0x08));
    pmu_set(AXP_ADC_CTRL, (uint8_t)(adc | 0x01));
    pmu_set(AXP_IRQ_EN2, (uint8_t)(irq | 0x08));
    pmu_set(AXP_IRQ_STATUS2, 0xFF); /* forget presses from before we started */
    return true;
}

static struct { int mv, pct; bool charging, usb; } bat = {.pct = -1};

static void pmu_battery(void)
{
    int s1 = pmu_get(AXP_STATUS1), s2 = pmu_get(AXP_STATUS2), pct = pmu_get(AXP_BAT_PERCENT);
    int vh = pmu_get(AXP_VBAT_H), vl = pmu_get(AXP_VBAT_H + 1);
    if (s1 < 0) return;
    bool present = s1 & 0x08, charging = s2 >= 0 && ((s2 >> 5) & 0x03) == 0x01;
    bat.pct = present && pct >= 0 && pct <= 100 ? pct : -1, bat.charging = charging, bat.usb = s1 & 0x20;
    bat.mv = present && vh >= 0 && vl >= 0 ? (vh & 0x3F) << 8 | vl : 0;
    shell_battery(bat.pct, charging);
}

static bool pmu_pwr_pressed(void)
{
    int st = pmu_get(AXP_IRQ_STATUS2);
    if (st < 0 || !(st & 0x08)) return false;
    pmu_set(AXP_IRQ_STATUS2, 0x08);
    return true;
}

/* ---------- power: lit runs flat out, dark drops to 80 MHz and light-sleeps ---------- */
static esp_pm_lock_handle_t lit_cpu, lit_awake;
static void pm_start(void)
{
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = true};
    esp_err_t e = esp_pm_configure(&pm);
    if (e != ESP_OK) ESP_LOGW(TAG, "power management off: %s", esp_err_to_name(e));
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "lit", &lit_cpu);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "lit", &lit_awake);
    esp_pm_lock_acquire(lit_cpu), esp_pm_lock_acquire(lit_awake);
}

/* light sleep isolates every pin (an S3 workaround, not optional); these must hold through it */
static void pm_keep_pins(void)
{
    const gpio_num_t keep[] = {BSP_LCD_RST, BSP_LCD_TOUCH_RST, BSP_LCD_CS, BSP_POWER_AMP_IO, BSP_I2C_SCL, BSP_I2C_SDA, BOOT_GPIO};
    for (unsigned k = 0; k < sizeof keep / sizeof keep[0]; k++) gpio_sleep_sel_dis(keep[k]);
}

static void pm_lit(bool lit)
{
    if (lit) esp_pm_lock_acquire(lit_cpu), esp_pm_lock_acquire(lit_awake);
    else esp_pm_lock_release(lit_awake), esp_pm_lock_release(lit_cpu);
    ESP_LOGI(TAG, "chip %s", lit ? "awake" : "sleeping between wakeups");
}

/* 50 Hz: accelerometer and the BOOT key into the UI, plus a status line every 5 s */
static volatile int panel_want = 100, panel_lit = 100; /* the screen: 0 off (asleep), 25 dimmed, 100 */
static float render_ms, refr_ms, refr_worst;
static const char *refr_worst_on = "";
static volatile int frames_sent;
static int64_t render_start, refr_start;

static SemaphoreHandle_t ui_mutex;
void ui_lock(void) { xSemaphoreTakeRecursive(ui_mutex, portMAX_DELAY); }
void ui_unlock(void) { xSemaphoreGiveRecursive(ui_mutex); }

static void sensors_task(void *arg)
{
    (void)arg;
    bool imu = qmi_init(bsp_i2c_get_handle());
    bool power = pmu_init(bsp_i2c_get_handle());
    if (!power) ESP_LOGW(TAG, "AXP2101 not answering: no battery level, no PWR key");
    int64_t last_bat = 0, last_save = esp_timer_get_time(), last_log = last_save, last = last_save;
    int boot_prev = 1;
    bool lit_held = true;
    gpio_config_t io = {.pin_bit_mask = 1ULL << BOOT_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        int64_t now = esp_timer_get_time();
        float dt = (now - last) / 1e6f, a[3], g[3];
        last = now;
        int boot = gpio_get_level(BOOT_GPIO);
        bool have_a = imu && qmi_read(a, g), pwr = power && pmu_pwr_pressed();

        ui_lock();
        if (have_a) shell_imu(a[0], a[1], a[2], dt), shell_gyro(g[0], g[1], g[2], dt);
        shell_time(clock_now(), 0);
        if (now - last_save > 30000000) last_save = now, clock_save_now(); /* the clock: at most this far off after a reboot */
        /* the bottom key is GPIO 0; the top one reaches us as the AXP2101's short-press interrupt
           (a long press is the PMU's own power off) */
        if (boot_prev && !boot) shell_button(HEART_BTN_BOOT);
        if (pwr) shell_button(HEART_BTN_PWR);
        if (power && now - last_bat > 2000000) last_bat = now, pmu_battery();
        panel_want = heart_display_level();
        ui_unlock();
        boot_prev = boot;
        if (lit_held != (panel_want > 0)) lit_held = panel_want > 0, pm_lit(lit_held);

        if (now - last_log > 5000000) {
            last_log = now;
            char where[16];
            ui_lock();
            snprintf(where, sizeof where, "%s", shell_where());
            ui_unlock();
            ESP_LOGI(TAG, "screen %s: %d frames/s to the panel, render %.1f ms, reactor %.0f ms", where,
                     frames_sent / 5, render_ms, heart_frame_ms());
            ESP_LOGI(TAG, "uptime %lld s, clock %lld, battery %s %d mV%s, steps %d, free psram=%u internal=%u",
                     (long long)uptime_s(), (long long)clock_now(), shell_battery_text(), bat.mv, bat.usb ? ", USB" : "",
                     heart_steps(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            ESP_LOGI(TAG, "worst refresh in 5 s: %.0f ms (%s)", refr_worst, refr_worst_on);
            refr_worst = 0;
            frames_sent = 0;
        }
    }
}

/* ---------- the audio: the heart's voice out of the ES8311, the mic into the ES7210 ---------- */
#define AUDIO_RATE 16000
#define MIC_GAIN_DB 24 /* ui/mic.c's MIC_SPL_OFFSET assumes this */

static void mic_task(void *arg)
{
    (void)arg;
    esp_codec_dev_handle_t mic = bsp_audio_codec_microphone_init();
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 1, .bits_per_sample = 16};
    if (!mic || esp_codec_dev_open(mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "microphone init failed: no noise meter");
        vTaskDelete(NULL);
    }
    esp_codec_dev_set_in_gain(mic, MIC_GAIN_DB);
    static int16_t buf[AUDIO_RATE / 50];
    bool open = true;
    for (int k = 0;; k++) {
        if (k % 25 == 0) { /* twice a second: does anyone listen? (the noise meter) */
            ui_lock();
            bool want = !strcmp(shell_where(), "noise");
            ui_unlock();
            if (want != open) {
                if (want) open = esp_codec_dev_open(mic, &fs) == ESP_CODEC_DEV_OK, esp_codec_dev_set_in_gain(mic, MIC_GAIN_DB);
                else esp_codec_dev_close(mic), mic_stop(), open = false;
                ESP_LOGI(TAG, "microphone %s", open ? "on" : "off");
            }
        }
        if (!open) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (esp_codec_dev_read(mic, buf, sizeof buf) == ESP_CODEC_DEV_OK) mic_feed(buf, AUDIO_RATE / 50, AUDIO_RATE);
        else vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void audio_task(void *arg)
{
    (void)arg;
    esp_codec_dev_handle_t spk = bsp_audio_codec_speaker_init();
    if (!spk) {
        ESP_LOGW(TAG, "speaker init failed, the heart stays silent");
        vTaskDelete(NULL);
    }
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 1, .bits_per_sample = 16};
    esp_codec_dev_open(spk, &fs);
    esp_codec_dev_set_out_vol(spk, 70);
    xTaskCreate(mic_task, "mic", 3072, NULL, 4, NULL); /* after the speaker: it set up the I2S both share */
    static int16_t buf[256];
    bool open = true;
    int dark_ms = 0; /* how long the screen has been dark: a wake-up tap right after must not hit a codec reopen */
    for (;;) {
        if (!panel_want) dark_ms += 20; else dark_ms = 0;
        if (!voice_busy()) {
            /* an open I2S keeps the chip awake: shut it once the screen has been dark a while (and the mic, sharing it, is shut) */
            if (open && !panel_want && dark_ms > 3000) esp_codec_dev_close(spk), open = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!open) open = true, esp_codec_dev_open(spk, &fs), esp_codec_dev_set_out_vol(spk, 70);
        voice_render(buf, 256);
        esp_codec_dev_write(spk, buf, sizeof buf);
    }
}

/* ---------- the display: our own LVGL port, synced to the panel's scan ----------
   The panel's TE (tearing effect) pulse is wired to GPIO 13 (60 Hz, high in vertical blanking).
   LVGL draws only what changed into a full frame buffer in PSRAM (direct mode). When a frame
   is done the changed rows wait for TE and then stream to the panel without a pause,
   byte-swapped through two internal DMA bounce buffers at 80 MHz QSPI. LVGL draws byte-swapped,
   so the rows go straight from the frame. */
#define LCD_TE_GPIO 13
#define LCD_QSPI_HZ (80 * 1000 * 1000)
#define LCD_W BSP_LCD_H_RES
#define LCD_H BSP_LCD_V_RES
#define LCD_CHUNK 8192
#define LCD_QUEUE 3
static esp_lcd_panel_io_handle_t lcd_io;
static esp_lcd_panel_handle_t lcd_panel;
static esp_lcd_touch_handle_t lcd_touch;
static SemaphoreHandle_t te_sem, chunk_free, ui_mutex, stream_req, flushed;
static uint8_t *chunk_buf[2];
static lv_area_t box, dirty = {0, LCD_H, LCD_W - 1, -1};
static const uint16_t *frame;
static lv_display_t *disp_flushing;

static void brightness(int percent) /* the CO5300's 0x51, as the BSP sends it */
{
    uint8_t v = (uint8_t)(percent * 255 / 100);
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x51 << 8, &v, 1);
}

static void IRAM_ATTR te_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(te_sem, &woken);
    if (woken) portYIELD_FROM_ISR();
}

static bool IRAM_ATTR chunk_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(chunk_free, &woken);
    return woken == pdTRUE;
}

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    if (a->y1 < dirty.y1) dirty.y1 = a->y1;
    if (a->y2 > dirty.y2) dirty.y2 = a->y2;
    if (!lv_display_flush_is_last(d)) { lv_display_flush_ready(d); return; }
    render_ms += ((esp_timer_get_time() - render_start) / 1000.0f - render_ms) * 0.1f;
    box = (lv_area_t){0, dirty.y1 & ~1, LCD_W - 1, dirty.y2 | 1}; /* whole rows: contiguous in the frame */
    if (box.y2 >= LCD_H) box.y2 = LCD_H - 1;
    dirty = (lv_area_t){0, LCD_H, LCD_W - 1, -1};
    frame = (const uint16_t *)px, disp_flushing = d;
    xSemaphoreTake(flushed, 0); /* a "done" left over from a flush nobody waited for */
    xSemaphoreGive(stream_req);
}

static void rows_out(int y1, int y2, const uint16_t *src)
{
    const int x1 = 6, x2 = LCD_W - 1 + 6; /* the panel's column offset, as the BSP sets it */
    uint8_t ca[4] = {x1 >> 8, x1 & 0xFF, x2 >> 8, x2 & 0xFF}, ra[4] = {y1 >> 8, y1 & 0xFF, y2 >> 8, y2 & 0xFF};
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x2A << 8, ca, 4);
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x2B << 8, ra, 4);
    size_t total = (size_t)(y2 - y1 + 1) * LCD_W * 2, off = 0;
    for (int n = 0; off < total; n ^= 1) {
        size_t len = total - off < LCD_CHUNK ? total - off : LCD_CHUNK;
        if (xSemaphoreTake(chunk_free, pdMS_TO_TICKS(100)) != pdTRUE) break; /* a lost frame beats a frozen screen */
        memcpy(chunk_buf[n], (const uint8_t *)src + off, len);
        esp_lcd_panel_io_tx_color(lcd_io, 0x32 << 24 | (off ? 0x3C : 0x2C) << 8, chunk_buf[n], len);
        off += len;
    }
    for (int k = 0; k < 2; k++) xSemaphoreTake(chunk_free, pdMS_TO_TICKS(100));
    for (int k = 0; k < 2; k++) xSemaphoreGive(chunk_free);
}

static void panel_task(void *arg)
{
    (void)arg;
    for (;;) {
        bool req = xSemaphoreTake(stream_req, pdMS_TO_TICKS(50)) == pdTRUE;
        if (panel_want != panel_lit || bright_changed) { /* on or off: from here, so nothing else talks to the panel */
            bright_changed = false;
            int was = panel_lit;
            panel_lit = panel_want;
            if (!panel_lit) brightness(0), esp_lcd_panel_disp_on_off(lcd_panel, false);
            else {
                if (!was) esp_lcd_panel_disp_on_off(lcd_panel, true);
                brightness(bright * panel_lit / 100);
            }
            ESP_LOGI(TAG, "screen %s", !panel_lit ? "off" : panel_lit < 100 ? "dimmed" : "on");
        }
        if (!req) continue;
        xSemaphoreTake(te_sem, 0);                 /* an old pulse does not count */
        xSemaphoreTake(te_sem, pdMS_TO_TICKS(25)); /* go on regardless if TE ever stops */
        lv_area_t r = box;
        frames_sent++;
        rows_out(r.y1, r.y2, frame + r.y1 * LCD_W);
        lv_display_flush_ready(disp_flushing);
        xSemaphoreGive(flushed);
    }
}

/* LVGL waits for a flush by spinning unless given this: block instead, and leave core 0 to the reactor and LVGL */
static void flush_wait(lv_display_t *d)
{
    (void)d;
    xSemaphoreTake(flushed, pdMS_TO_TICKS(200)); /* given by the panel task right after flush_ready */
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    esp_lcd_touch_point_data_t p;
    uint8_t n = 0;
    esp_lcd_touch_read_data(lcd_touch);
    esp_lcd_touch_get_data(lcd_touch, &p, &n, 1);
    if (n) data->point.x = p.x, data->point.y = p.y;
    data->state = n ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static uint32_t tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void lvgl_task(void *arg)
{
    (void)arg;
    for (;;) {
        ui_lock();
        uint32_t wait = lv_timer_handler();
        ui_unlock();
        /* the heart's tick asks every 4 ms; dark, nothing is drawn, so 20 times a second lets the chip sleep between */
        uint32_t cap = panel_lit ? 10 : 50;
        if (!panel_lit) wait = cap;
        vTaskDelay(pdMS_TO_TICKS(wait < 1 ? 1 : wait > cap ? cap : wait));
    }
}

static lv_display_t *display_start(void)
{
    /* the panel as bsp_display_new() sets it up, but at 80 MHz instead of 40 */
    const co5300_lcd_init_cmd_t init[] = {
        {0xFE, (uint8_t[]){0x20}, 1, 0}, {0x19, (uint8_t[]){0x10}, 1, 0}, {0x1C, (uint8_t[]){0xA0}, 1, 0},
        {0xFE, (uint8_t[]){0x00}, 1, 0}, {0xC4, (uint8_t[]){0x80}, 1, 0}, {0x3A, (uint8_t[]){0x55}, 1, 0},
        {0x35, (uint8_t[]){0x00}, 1, 0}, /* TE on: the pulse on GPIO 13 */
        {0x53, (uint8_t[]){0x20}, 1, 0}, {0x51, (uint8_t[]){0xFF}, 1, 0}, {0x63, (uint8_t[]){0xFF}, 1, 0},
        {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0}, {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
        {0x11, NULL, 0, 600}, {0x29, NULL, 0, 0},
    };
    const spi_bus_config_t bus = CO5300_PANEL_BUS_QSPI_CONFIG(BSP_LCD_PCLK, BSP_LCD_DATA0, BSP_LCD_DATA1, BSP_LCD_DATA2, BSP_LCD_DATA3,
                                                              LCD_CHUNK);
    ESP_ERROR_CHECK(spi_bus_initialize(BSP_LCD_SPI_NUM, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t io_cfg = CO5300_PANEL_IO_QSPI_CONFIG(BSP_LCD_CS, chunk_sent, NULL);
    io_cfg.pclk_hz = LCD_QSPI_HZ;
    io_cfg.trans_queue_depth = LCD_QUEUE;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BSP_LCD_SPI_NUM, &io_cfg, &lcd_io));
    co5300_vendor_config_t vendor = {.init_cmds = init, .init_cmds_size = sizeof init / sizeof init[0], .flags = {.use_qspi_interface = 1}};
    const esp_lcd_panel_dev_config_t pcfg = {.reset_gpio_num = BSP_LCD_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                                             .bits_per_pixel = BSP_LCD_BITS_PER_PIXEL, .vendor_config = &vendor};
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(lcd_io, &pcfg, &lcd_panel));
    esp_lcd_panel_set_gap(lcd_panel, 0x06, 0);
    esp_lcd_panel_reset(lcd_panel);
    esp_lcd_panel_init(lcd_panel);
    esp_lcd_panel_disp_on_off(lcd_panel, true);

    te_sem = xSemaphoreCreateBinary();
    chunk_free = xSemaphoreCreateCounting(2, 2);
    for (int k = 0; k < 2; k++) chunk_buf[k] = heap_caps_malloc(LCD_CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    assert(chunk_buf[0] && chunk_buf[1]);
    stream_req = xSemaphoreCreateBinary();
    flushed = xSemaphoreCreateBinary();
    ui_mutex = xSemaphoreCreateRecursiveMutex();
    gpio_config_t te = {.pin_bit_mask = 1ULL << LCD_TE_GPIO, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE};
    gpio_config(&te);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(LCD_TE_GPIO, te_isr, NULL);

    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *disp = lv_display_create(LCD_W, LCD_H);
    size_t fb_size = LCD_W * LCD_H * 2;
    void *fb = heap_caps_aligned_alloc(64, fb_size, MALLOC_CAP_SPIRAM);
    assert(fb);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED); /* big-endian, as the panel takes it */
    lv_display_set_buffers(disp, fb, NULL, fb_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_flush_wait_cb(disp, flush_wait);

    bsp_display_cfg_t tcfg = {.touch_flags = {.swap_xy = 0, .mirror_x = 1, .mirror_y = 1}};
    ESP_ERROR_CHECK(bsp_touch_new(&tcfg, &lcd_touch));
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read);
    xTaskCreatePinnedToCore(panel_task, "panel", 4096, NULL, 7, NULL, 0);
    return disp;
}

/* ---------- the reactor on both cores ---------- */
static TaskHandle_t reactor_worker;
static SemaphoreHandle_t reactor_done;
static struct { void (*job)(void *, int, int); void *ctx; int y0, y1; } reactor_band;

static void reactor_worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        reactor_band.job(reactor_band.ctx, reactor_band.y0, reactor_band.y1);
        xSemaphoreGive(reactor_done);
    }
}

static float reactor_split = 0.5f; /* share of the rows for the worker, steered so both bands take as long */
static void reactor_two_cores(void (*job)(void *, int, int), void *ctx, int y0, int y1)
{
    int mid = y0 + (int)((y1 - y0) * reactor_split);
    reactor_band.job = job, reactor_band.ctx = ctx, reactor_band.y0 = y0, reactor_band.y1 = mid;
    int64_t t0 = esp_timer_get_time();
    xTaskNotifyGive(reactor_worker);
    job(ctx, mid, y1);
    int64_t t1 = esp_timer_get_time();
    xSemaphoreTake(reactor_done, portMAX_DELAY);
    int64_t t2 = esp_timer_get_time();
    /* move the split toward the side that finished last */
    float mine = (float)(t1 - t0), theirs = (float)(t2 - t1);
    if (mine + theirs > 0) reactor_split += 0.15f * (mine - theirs) / (mine + theirs);
    reactor_split = reactor_split < 0.15f ? 0.15f : reactor_split > 0.85f ? 0.85f : reactor_split;
}

/* the reactor renders in the background: this task draws the next frame (with the worker, on
   both cores) while LVGL shows the current one. Below LVGL's priority on core 0. */
static TaskHandle_t reactor_master;
static struct { reactor_t *r; uint16_t *buf; int w, h; } reactor_job;

static void reactor_master_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        reactor_draw(reactor_job.r, reactor_job.buf, reactor_job.w, reactor_job.h);
        reactor_busy = 0;
    }
}

static void reactor_start_bg(reactor_t *r, uint16_t *buf, int w, int h)
{
    reactor_job.r = r, reactor_job.buf = buf, reactor_job.w = w, reactor_job.h = h;
    reactor_busy = 1;
    xTaskNotifyGive(reactor_master);
}

/* how long LVGL spends on a refresh, averaged, for the status line */
static void refr_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { render_start = esp_timer_get_time(); return; }
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) refr_start = esp_timer_get_time();
    else {
        float ms = (esp_timer_get_time() - refr_start) / 1000.0f;
        refr_ms += (ms - refr_ms) * 0.1f;
        if (ms > refr_worst) refr_worst = ms, refr_worst_on = shell_where();
    }
}

void app_main(void)
{
    pm_start();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    reactor_done = xSemaphoreCreateBinary();
    /* on the core LVGL is not pinned to; same priority so it gets the CPU as soon as a band is ready */
    xTaskCreatePinnedToCore(reactor_worker_task, "reactor", 5120, NULL, 6, &reactor_worker, 1);
    reactor_parallel = reactor_two_cores;
    xTaskCreatePinnedToCore(reactor_master_task, "reactor bg", 5120, NULL, 4, &reactor_master, 0);
    reactor_start = reactor_start_bg;
    lv_display_t *disp = display_start();
    brightness(bright);
    pm_keep_pins(); /* after the drivers set them up */

    ui_lock();
    lv_rand_set_seed(esp_random());
    clock_load();
    shell_on_set_time(clock_set);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_READY, NULL);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_RENDER_START, NULL);
    shell_create();    /* the heart, the menu, the apps (reactor_bake runs on both cores here) */
    heart_wake_up();   /* the ignition sequence */
    shell_time(clock_now(), 0);
    ui_unlock();
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", 8192, NULL, 6, NULL, 0); /* core 0; the reactor worker has core 1 */

    voice_init(AUDIO_RATE);
    xTaskCreate(sensors_task, "sensors", 4096, NULL, 5, NULL);
    xTaskCreate(audio_task, "audio", 4096, NULL, 6, NULL);

    net_start(); /* Wi-Fi sleeps until the chat app opens it */
}
