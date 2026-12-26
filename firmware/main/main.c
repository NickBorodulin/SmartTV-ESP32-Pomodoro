/*
 * Pomodoro v0.13.0
 *
 * ESP32 firmware for the GeekMagic SmallTV Pro.
 *   - CLOCK mode: station-only Wi-Fi, NTP clock on the 240x240 ST7789;
 *   - SETUP mode: setup access point + QR code read from LittleFS;
 *   - OTA via the clock's own HTTP page, two app slots, rollback;
 *   - tap / hold the touch pad (GPIO32): five-screen carousel, per-screen tap
 *     actions (goal/humidity, timer, mini apps, weather views);
 *   - use the web button or simply wait for the connection timeout to enter
 *     SETUP mode (long press now opens the screen carousel);
 *   - Pomodoro timer with a tomato face, brightness PWM and daily statistics;
 *   - night brightness schedule, clock faces, weather and remembered Wi-Fi.
 *
 * The HTML page and the QR picture live in LittleFS on the data partition.
 * The copies embedded in the application are only used to seed the files
 * on the first boot after the upgrade (there is no serial cable needed).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <math.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "app_control.h"
#include "appdata.h"
#include "board.h"
#include "captive.h"
#include "display.h"
#include "facepack.h"
#include "flip_face.h"
#include "i18n.h"
#include "orig_pomo_icons.h"
#include "pomodoro.h"
#include "settings.h"
#include "storage.h"
#include "theme.h"
#include "touch.h"
#include "web.h"
#include "weather.h"
#include "wifi.h"
#include "win95_icons.h"

static const char *TAG = "pomodoro";

/* Time survives a software restart (e.g. after OTA) in RTC memory. RTC_NOINIT
 * is the attribute that survives esp_restart(); RTC_DATA_ATTR is reloaded
 * from the image on a restart. A magic value makes sure stale RTC bytes from
 * another firmware / power-on garbage are not trusted. */
#define POMO_RTC_MAGIC 0x504F4D54u /* "POMT" */
RTC_NOINIT_ATTR static uint32_t s_saved_time_magic;
RTC_NOINIT_ATTR static time_t s_saved_time;

/* One-shot request to restart into Wi-Fi setup mode. Consumed at boot. */
RTC_NOINIT_ATTR static uint32_t s_setup_magic;
RTC_NOINIT_ATTR static uint8_t s_setup_requested;

void app_request_setup(void)
{
    s_setup_requested = 1;
    s_setup_magic = POMO_RTC_MAGIC;
    ESP_LOGI(TAG, "restarting into Wi-Fi SETUP mode");
    esp_restart();
}

/* ------------------------------------------------------------------ */
/* Colours (RGB565)                                                    */
/* ------------------------------------------------------------------ */

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Built-in colours are the defaults; an active theme replaces the palette. */
#define COL_BG        theme_color(THEME_COLOR_BG)
#define COL_TEXT      theme_color(THEME_COLOR_TEXT)
#define COL_TITLE     theme_color(THEME_COLOR_ACCENT)
#define COL_MUTED     theme_color(THEME_COLOR_MUTED)
#define COL_GREEN     theme_color(THEME_COLOR_GREEN)
#define COL_LINE      theme_color(THEME_COLOR_LINE)
#define COL_AMBER     theme_color(THEME_COLOR_AMBER)
#define COL_CYAN      theme_color(THEME_COLOR_CYAN)
#define COL_MAGENTA   theme_color(THEME_COLOR_MAGENTA)
#define COL_CARD      theme_color(THEME_COLOR_CARD)

/* Original Pomodoro screen palette (ui_kit.h of smalltv-pomodoro). */
#define COL_POMO_BG    theme_color(THEME_COLOR_POMO_BG)
#define COL_POMO_DIM   theme_color(THEME_COLOR_POMO_DIM)
#define COL_POMO_MUTED theme_color(THEME_COLOR_POMO_MUTED)
#define COL_POMO_TEXT  theme_color(THEME_COLOR_POMO_TEXT)
#define COL_POMO_SHORT theme_color(THEME_COLOR_POMO_SHORT)
#define COL_POMO_LONG  theme_color(THEME_COLOR_POMO_LONG)
#define COL_WX_BG      theme_color(THEME_COLOR_WX_BG)
#define COL_WIN95_TEAL theme_color(THEME_COLOR_WIN95_TEAL)

/* Device-level screens (the five-item carousel uses this order). */
enum {
    DEV_SCREEN_CLOCK = 0,
    DEV_SCREEN_FOCUS,
    DEV_SCREEN_MINI,
    DEV_SCREEN_WEATHER,
    DEV_SCREEN_SETTINGS,
    DEV_SCREEN_COUNT
};

static uint8_t s_screen = DEV_SCREEN_CLOCK;
static volatile uint8_t s_screen_request = 0xFF;

void app_request_screen(uint8_t screen)
{
    if (screen < DEV_SCREEN_COUNT) s_screen_request = screen;
}

uint8_t app_current_screen(void) { return s_screen; }

static bool s_carousel_open;
static uint8_t s_carousel_index;
static uint8_t s_weather_view; /* 0 = now, 1 = next hours, 2 = 3 days */
static uint16_t s_weather_step_drawn = 0xFFFF;
static uint16_t s_settings_step_drawn = 0xFFFF;
#define BOOT_SPLASH_MS 5000u

#define MAX_MINI_APPS 12
static char s_mini_ids[MAX_MINI_APPS][FACEPACK_MAX_ID];
static int s_mini_count;
static int s_mini_index;
static bool s_mini_loaded;
static char s_mini_order_applied[sizeof(g_settings.mini_order)];

static bool screen_is_visible(uint8_t screen)
{
    return (g_settings.screen_hidden & (1u << screen)) == 0;
}

static int screen_visible_count(void)
{
    int n = 0;
    for (uint8_t i = 0; i < DEV_SCREEN_COUNT; ++i)
        if (screen_is_visible(i)) ++n;
    return n > 0 ? n : 1;
}

static uint8_t screen_visible_at(int index)
{
    int n = 0;
    for (int i = 0; i < DEV_SCREEN_COUNT; ++i) {
        uint8_t id = g_settings.screen_order[i];
        if (id >= DEV_SCREEN_COUNT || !screen_is_visible(id)) continue;
        if (n == index) return id;
        ++n;
    }
    for (int i = 0; i < DEV_SCREEN_COUNT; ++i) {
        uint8_t id = g_settings.screen_order[i];
        if (id < DEV_SCREEN_COUNT && screen_is_visible(id)) return id;
    }
    return DEV_SCREEN_CLOCK;
}

static int screen_visible_pos(uint8_t screen)
{
    int n = 0;
    for (int i = 0; i < DEV_SCREEN_COUNT; ++i) {
        uint8_t id = g_settings.screen_order[i];
        if (id >= DEV_SCREEN_COUNT || !screen_is_visible(id)) continue;
        if (id == screen) return n;
        ++n;
    }
    return -1;
}

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void centered_text(int y, const char *text, int scale, uint16_t color)
{
    int w = display_text_width(text, scale);
    int x = (LCD_H_RES - w) / 2;
    if (x < 0) {
        x = 0;
    }
    display_draw_text(x, y, text, scale, color);
}

/* Original gallery/timer text uses the 6x8 pixel cell. */
static void centered_text_6x8(int y, const char *text, int scale, uint16_t color)
{
    int w = display_text_width_6x8(text, scale);
    int x = (LCD_H_RES - w) / 2;
    if (x < 0) x = 0;
    display_draw_text_6x8(x, y, text, scale, color);
}

static bool time_is_valid(time_t t)
{
    return t > (time_t)1700000000;
}

/* ------------------------------------------------------------------ */
/* CLOCK mode screen                                                   */
/* ------------------------------------------------------------------ */

static void draw_header_color(uint16_t color)
{
    display_draw_text(12, 10, "POMODORO", theme_font_size(THEME_FONT_TITLE), color);
    char ver[16];
    snprintf(ver, sizeof(ver), "v%s", POMO_VERSION);
    int vw = display_text_width(ver, 1);
    display_draw_text(LCD_H_RES - 12 - vw, 16, ver, 1, COL_MUTED);
}

static void draw_header(void)
{
    draw_header_color(COL_TITLE);
}

static void draw_weather_line(int y, uint16_t color)
{
    if (!g_settings.weather_on) return;
    weather_info_t w;
    if (!weather_get(&w) || !w.valid) return;
    char line[80];
    const char *rain = (g_settings.weather_rain && weather_rain_expected())
                           ? i18n_get(I18N_RAIN_SUFFIX) : "";
    snprintf(line, sizeof(line), "%+d%s %s %s:%+d/%s:%+d%s",
             (int)lroundf(weather_display_temp(w.temp_c)),
             weather_unit_symbol(), weather_describe(w.code),
             i18n_get(I18N_HIGH),
             (int)lroundf(weather_display_temp(w.tmax[0])),
             i18n_get(I18N_LOW),
             (int)lroundf(weather_display_temp(w.tmin[0])), rain);
    centered_text(y, line, 1, color);
}

static void draw_ui_contents(time_t now)
{
    const bool valid = time_is_valid(now);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    draw_header();

    /* Big clock */
    char clock[8];
    if (valid) {
        snprintf(clock, sizeof(clock), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
    } else {
        snprintf(clock, sizeof(clock), "--:--");
    }
    centered_text(50, clock, theme_font_size(THEME_FONT_CLOCK), COL_TEXT);

    /* Date or a hint that SNTP has not answered yet. */
    if (valid) {
        char date[16];
        strftime(date, sizeof(date), "%d.%m.%Y", &tm_now);
        centered_text(102, date, theme_font_size(THEME_FONT_DATE), COL_MUTED);
    } else {
        centered_text(108, i18n_get(I18N_WAIT_TIME), theme_font_size(THEME_FONT_HINT), COL_MUTED);
    }
    draw_weather_line(118, COL_MUTED);

    display_fill_rect(24, 131, 192, 1, COL_LINE);

    /* Network / OTA hint area. In CLOCK mode the AP is off. */
    char ip[16] = "";
    char ssid[40] = "";
    if (wifi_is_connected() && wifi_get_ip(ip, sizeof(ip))) {
        centered_text(143, ip, 2, COL_GREEN);
        char url[40];
        snprintf(url, sizeof(url), "http://%s/", ip);
        centered_text(166, url, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text(184, i18n_get(I18N_OTA_READY), theme_font_size(THEME_FONT_LABEL), COL_TEXT);

        wifi_get_ssid(ssid, sizeof(ssid));
        char wifi_line[48];
        snprintf(wifi_line, sizeof(wifi_line), "WiFi: %s", ssid);
        if (strlen(wifi_line) > 27) {
            wifi_line[27] = '\0';
        }
        centered_text(207, wifi_line, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text_6x8(223, i18n_get(I18N_TAP_FOCUS_SETUP), theme_font_size(THEME_FONT_HINT), COL_LINE);
    } else {
        centered_text(145, "WiFi...", 2, COL_AMBER);
        wifi_get_ssid(ssid, sizeof(ssid));
        char ssid_line[48];
        snprintf(ssid_line, sizeof(ssid_line), "SSID: %s", ssid);
        if (strlen(ssid_line) > 28) {
            ssid_line[28] = '\0';
        }
        centered_text(170, ssid_line, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text(187, i18n_get(I18N_CONNECTING), theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text_6x8(210, i18n_get(I18N_TAP_FOCUS_SETUP), theme_font_size(THEME_FONT_HINT), COL_LINE);
    }
}

/* "Neon" clock face: same information layout, cyan/magenta palette and a
 * dark shadow behind the large time. */
static void draw_neon_contents(time_t now)
{
    const bool valid = time_is_valid(now);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    draw_header_color(COL_CYAN);

    char clock[8];
    if (valid) {
        snprintf(clock, sizeof(clock), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
    } else {
        snprintf(clock, sizeof(clock), "--:--");
    }
    const int clock_scale = theme_font_size(THEME_FONT_CLOCK);
    int cw = display_text_width(clock, clock_scale);
    int cx = (LCD_H_RES - cw) / 2;
    display_draw_text(cx + 2, 52, clock, clock_scale, COL_MAGENTA);
    display_draw_text(cx, 50, clock, clock_scale, COL_CYAN);

    if (valid) {
        char date[16];
        strftime(date, sizeof(date), "%d.%m.%Y", &tm_now);
        centered_text(102, date, theme_font_size(THEME_FONT_DATE), COL_MAGENTA);
    } else {
        centered_text(108, i18n_get(I18N_WAIT_TIME), theme_font_size(THEME_FONT_HINT), COL_MUTED);
    }
    draw_weather_line(118, COL_MAGENTA);

    display_fill_rect(24, 131, 192, 2, COL_CYAN);

    char ip[16] = "";
    char ssid[40] = "";
    if (wifi_is_connected() && wifi_get_ip(ip, sizeof(ip))) {
        centered_text(143, ip, 2, COL_CYAN);
        char url[40];
        snprintf(url, sizeof(url), "http://%s/", ip);
        centered_text(166, url, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text(184, i18n_get(I18N_OTA_READY), theme_font_size(THEME_FONT_LABEL), COL_MAGENTA);
        wifi_get_ssid(ssid, sizeof(ssid));
        char wifi_line[48];
        snprintf(wifi_line, sizeof(wifi_line), "WiFi: %s", ssid);
        if (strlen(wifi_line) > 27) wifi_line[27] = '\0';
        centered_text(207, wifi_line, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text_6x8(223, i18n_get(I18N_TAP_FOCUS_SETUP), theme_font_size(THEME_FONT_HINT), COL_LINE);
    } else {
        centered_text(145, "WiFi...", 2, COL_AMBER);
        wifi_get_ssid(ssid, sizeof(ssid));
        char ssid_line[48];
        snprintf(ssid_line, sizeof(ssid_line), "SSID: %s", ssid);
        if (strlen(ssid_line) > 28) ssid_line[28] = '\0';
        centered_text(170, ssid_line, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text(187, i18n_get(I18N_CONNECTING), theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text_6x8(210, i18n_get(I18N_TAP_FOCUS_SETUP), theme_font_size(THEME_FONT_HINT), COL_LINE);
    }
}

/* ------------------------------------------------------------------ */
/* Pomodoro screen                                                     */
/* ------------------------------------------------------------------ */

/* Pixel-art mascot from the original smalltv-pomodoro project (GPL-3.0):
 * assets/tomate_focado.txt, tomate_feliz.txt, tomate_relax.txt,
 * tomate_dormindo.txt, palette assets/paletas/tomate.txt. */
static const char *const TOMATE_FOCADO[16] = {
    "......gGGg......",
    "....gGGGGGGg....",
    "...rRRgGGgRRr...",
    "..rRRRRggRRRRr..",
    ".rRhhRRRRRRRRRr.",
    ".rRhRRRRRRRRRRr.",
    "rRRRkRRRRRRkRRRr",
    "rRRRRkRRRRkRRRRr",
    "rRRRRRRRRRRRRRRr",
    "rRRRRkRRRRkRRRRr",
    "rRRRRRRRRRRRRRRr",
    ".rRRRRRRRRRRRRr.",
    ".rRRRRkkkkRRRRr.",
    "..rrRRRRRRRRrr..",
    "....rrrrrrrr....",
    "................",
};
static const char *const TOMATE_FELIZ[16] __attribute__((unused)) = {
    "......gGGg......",
    "....gGGGGGGg....",
    "...rRRgGGgRRr...",
    "..rRRRRggRRRRr..",
    ".rRhhRRRRRRRRRr.",
    ".rRhRRRRRRRRRRr.",
    "rRRRRRRRRRRRRRRr",
    "rRRRRRRRRRRRRRRr",
    "rRRRRkRRRRkRRRRr",
    "rRRRRkRRRRkRRRRr",
    "rRRpRRRRRRRRpRRr",
    ".rRRRRkRRkRRRRr.",
    ".rRRRRRkkRRRRRr.",
    "..rrRRRRRRRRrr..",
    "....rrrrrrrr....",
    "................",
};
static const char *const TOMATE_RELAX[16] = {
    "......gGGg......",
    "....gGGGGGGg....",
    "...rRRgGGgRRr...",
    "..rRRRRggRRRRr..",
    ".rRhhRRRRRRRRRr.",
    ".rRhRRRRRRRRRRr.",
    "rRRRRRRRRRRRRRRr",
    "rRRRRRRRRRRRRRRr",
    "rRRRRkRRRRkRRRRr",
    "rRRRkRkRRkRkRRRr",
    "rRRpRRRRRRRRpRRr",
    ".rRRRRRkkRRRRRr.",
    ".rRRRRRppRRRRRr.",
    "..rrRRRRRRRRrr..",
    "....rrrrrrrr....",
    "................",
};
static const char *const TOMATE_DORMINDO[16] = {
    "......gGGg......",
    "....gGGGGGGg....",
    "...rRRgGGgRRr...",
    "..rRRRRggRRRRr..",
    ".rRhhRRRRRRRRRr.",
    ".rRhRRRRRRRRRRr.",
    "rRRRRRRRRRRRRRRr",
    "rRRRRRRRRRRRRRRr",
    "rRRRRRRRRRRRRRRr",
    "rRRRkkRRRRkkRRRr",
    "rRRRRRRRRRRRRRRr",
    ".rRRRRRRRRRRRRr.",
    ".rRRRRRkkRRRRRr.",
    "..rrRRRRRRRRrr..",
    "....rrrrrrrr....",
    "................",
};

static uint16_t tomato_color(char c)
{
    switch (c) {
    case 'R': return RGB565(232, 64, 47);
    case 'r': return RGB565(168, 38, 30);
    case 'h': return RGB565(255, 145, 120);
    case 'G': return RGB565(96, 196, 84);
    case 'g': return RGB565(46, 128, 52);
    case 'k': return RGB565(40, 14, 12);
    case 'p': return RGB565(255, 160, 160);
    case 'w': return 0xFFFF;
    case 'm': return RGB565(122, 16, 16);
    default: return COL_BG;
    }
}

static void draw_tomato_rows(const char *const *rows, int x0, int y0, int scale)
{
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            char c = rows[y][x];
            if (c != '.') {
                display_fill_rect(x0 + x * scale, y0 + y * scale,
                                  scale, scale, tomato_color(c));
            }
        }
    }
}

/* ---- Original Pomodoro timer screen (ui.cpp: uiRenderPomodoro) ---- */

static void fill_circle565(int cx, int cy, int r, uint16_t color)
{
    if (r <= 0) return;
    for (int dy = -r; dy <= r; ++dy) {
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        display_fill_rect(cx - dx, cy + dy, 2 * dx + 1, 1, color);
    }
}

static uint16_t mix565(uint16_t a, uint16_t b, int n)
{
    if (n <= 0) return a;
    if (n >= 16) return b;
    int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + (br - ar) * n / 16) << 11) |
                      ((ag + (bg - ag) * n / 16) << 5) |
                      (ab + (bb - ab) * n / 16));
}

/* 5x7 pixel-art digits from the original (ui.cpp DM[11][7]). */
static const uint8_t POMO_DM[10][7] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F},
    {0x1F, 0x01, 0x02, 0x06, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
};

static void pomo_dm_digit(int x, int y, int d, int p, uint16_t color)
{
    if (d < 0 || d > 9) return;
    for (int row = 0; row < 7; ++row) {
        uint8_t bits = POMO_DM[d][row];
        for (int col = 0; col < 5; ++col) {
            if (bits & (0x10 >> col)) {
                display_fill_rect(x + col * p, y + row * p, p, p, color);
            }
        }
    }
}

static void draw_sprite4bpp(const pomo_icon_sprite_t *sp, int x, int y, int scale)
{
    if (!sp) return;
    const int n = (int)sp->w * (int)sp->h;
    for (int i = 0; i < n; ++i) {
        uint8_t v = (i & 1) ? (sp->px[i / 2] & 15) : (sp->px[i / 2] >> 4);
        if (v == 0 || v > sp->pal_count) continue;
        display_fill_rect(x + (i % sp->w) * scale, y + (i / sp->w) * scale,
                          scale, scale, sp->pal[v - 1]);
    }
}

static void draw_fim_frame(uint32_t ms)
{
    int frame = (int)((ms / POMO_FIM_FRAME_MS) % POMO_FIM_FRAMES);
    const int fw = POMO_FIM_W, fh = POMO_FIM_H;
    const int frame_bytes = (fw * fh + 1) / 2;
    const uint8_t *px = POMO_FIM_PX + frame * frame_bytes;
    for (int i = 0; i < fw * fh; ++i) {
        uint8_t v = (i & 1) ? (px[i / 2] & 15) : (px[i / 2] >> 4);
        if (v == 0 || v > 11) continue;
        display_fill_rect(104 + (i % fw) * 2, 138 + (i / fw) * 2, 2, 2, POMO_FIM_PAL[v - 1]);
    }
}

static void draw_pomo_ring(uint16_t accent, uint32_t remaining, uint32_t total)
{
    int target = 0;
    if (total > 0) {
        target = (int)((uint64_t)remaining * 360u / total);
        if (target > 360) target = 360;
    }
    for (int d = 0; d < 360; ++d) {
        float a = (float)(d - 90) * 0.0174532925f;
        fill_circle565(120 + (int)lroundf(cosf(a) * 110.0f),
                       120 + (int)lroundf(sinf(a) * 110.0f), 6, COL_POMO_DIM);
    }
    /* Coloured = time left. At start the whole ring is filled; as the
     * remaining fraction shrinks its far end retreats counter-clockwise. */
    for (int d = 0; d < target; ++d) {
        float a = (float)(d - 90) * 0.0174532925f;
        fill_circle565(120 + (int)lroundf(cosf(a) * 110.0f),
                       120 + (int)lroundf(sinf(a) * 110.0f), 6, accent);
    }
}

static void draw_pomodoro_contents(const pomo_snapshot_t *snap)
{
    const bool is_work = (snap->phase == POMO_PHASE_WORK ||
                          snap->phase == POMO_PHASE_IDLE);
    const unsigned act = g_settings.activity <= 4 ? g_settings.activity : 0;
    const uint16_t accent = is_work ? COL_TITLE
                          : (snap->phase == POMO_PHASE_SHORT ? COL_POMO_SHORT : COL_POMO_LONG);

    uint32_t ring_total = snap->total_ms;
    uint32_t ring_remaining = snap->remaining_ms;
    if (snap->phase == POMO_PHASE_IDLE) {
        ring_total = ring_remaining = (uint32_t)g_settings.work_min * 60000u;
    }
    draw_pomo_ring(accent, ring_remaining, ring_total);

    const char *label = is_work ? i18n_get((i18n_id_t)(I18N_ACT_READ + act))
                                : i18n_get(snap->phase == POMO_PHASE_SHORT
                                           ? I18N_SHORT_BREAK : I18N_LONG_BREAK);
    centered_text_6x8(46, label, theme_font_size(THEME_FONT_LABEL), accent);

    uint32_t secs = (ring_remaining + 999u) / 1000u;
    int mins = (int)(secs / 60u);
    if (mins > 99) mins = 99;
    int ss = (int)(secs % 60u);
    const int X[4] = {44, 79, 132, 167};
    const int Y = 70, P = 6;
    uint16_t digit_col = snap->running ? accent : mix565(accent, COL_POMO_BG, 9);
    bool colon = snap->running;
    if (!colon) {
        time_t now = time(NULL);
        if (!time_is_valid(now)) colon = true;
        else {
            struct tm tm_now;
            localtime_r(&now, &tm_now);
            colon = (tm_now.tm_sec % 2) == 0;
        }
    }
    const int v[4] = {mins / 10, mins % 10, ss / 10, ss % 10};
    for (int i = 0; i < 4; ++i) pomo_dm_digit(X[i], Y, v[i], P, digit_col);
    if (colon) {
        display_fill_rect(117, Y + 2 * P, P, P, digit_col);
        display_fill_rect(117, Y + 4 * P, P, P, digit_col);
    }

    int total = g_settings.long_every ? g_settings.long_every : 1;
    int done = snap->phase == POMO_PHASE_LONG ? total : (snap->cycle_done % total);
    int gap = 16;
    int x0 = 120 - (total - 1) * gap / 2;
    for (int i = 0; i < total; ++i) {
        int cx = x0 + i * gap;
        if (i < done) {
            fill_circle565(cx, 129, 4, COL_TITLE);
        } else {
            fill_circle565(cx, 129, 4, COL_POMO_MUTED);
            fill_circle565(cx, 129, 3, COL_POMO_BG);
        }
    }

    if (snap->celebrate) {
        draw_fim_frame((uint32_t)now_ms());
    } else {
        const char *const *rows = !snap->running ? TOMATE_DORMINDO
                                  : is_work ? TOMATE_FOCADO : TOMATE_RELAX;
        draw_tomato_rows(rows, 86, 144, 2);
        if (is_work) draw_sprite4bpp(POMO_ACTIVITY_ICONS[act], 122, 144, 2);
        else draw_sprite4bpp(&POMO_ICON_CAFE, 122, 144, 2);
    }

    char st[48] = "";
    if (snap->phase == POMO_PHASE_IDLE) {
        snprintf(st, sizeof(st), "%s", i18n_get(I18N_READY));
    } else if (!snap->running) {
        snprintf(st, sizeof(st), "%s", i18n_get(I18N_PAUSED));
    } else {
        time_t now = time(NULL);
        if (time_is_valid(now)) {
            time_t end = now + (time_t)((snap->remaining_ms + 999u) / 1000u);
            struct tm et;
            localtime_r(&end, &et);
            snprintf(st, sizeof(st), "%s %02d:%02d", i18n_get(I18N_ENDS),
                     et.tm_hour, et.tm_min);
        }
    }
    if (st[0]) centered_text_6x8(186, st, theme_font_size(THEME_FONT_HINT), snap->running ? COL_POMO_MUTED : COL_POMO_TEXT);
}

static void mini_reload(void)
{
    static facepack_entry_t entries[16];
    char prev[FACEPACK_MAX_ID] = "";
    if (s_mini_loaded && s_mini_count > 0 && s_mini_index >= 0 && s_mini_index < s_mini_count)
        snprintf(prev, sizeof(prev), "%s", s_mini_ids[s_mini_index]);

    int n = facepack_list(entries, 16);
    char installed[MAX_MINI_APPS][FACEPACK_MAX_ID];
    int ni = 0;
    for (int i = 0; i < n && ni < MAX_MINI_APPS; ++i) {
        if (entries[i].kind == FACEPACK_KIND_APP)
            snprintf(installed[ni++], FACEPACK_MAX_ID, "%s", entries[i].id);
    }

    char ordered[MAX_MINI_APPS][FACEPACK_MAX_ID];
    bool used[MAX_MINI_APPS] = {false};
    int no = 0;
    const char *p = g_settings.mini_order;
    while (*p && no < MAX_MINI_APPS) {
        while (*p == ',') ++p;
        const char *start = p;
        while (*p && *p != ',') ++p;
        int len = (int)(p - start);
        if (len <= 0 || len >= FACEPACK_MAX_ID) continue;
        for (int i = 0; i < ni && no < MAX_MINI_APPS; ++i) {
            if (!used[i] && (int)strlen(installed[i]) == len &&
                strncmp(installed[i], start, (size_t)len) == 0) {
                used[i] = true;
                snprintf(ordered[no++], FACEPACK_MAX_ID, "%s", installed[i]);
            }
        }
    }
    for (int i = 0; i < ni && no < MAX_MINI_APPS; ++i) {
        if (!used[i]) snprintf(ordered[no++], FACEPACK_MAX_ID, "%s", installed[i]);
    }
    s_mini_count = no;
    s_mini_index = 0;
    for (int i = 0; i < no; ++i) {
        snprintf(s_mini_ids[i], FACEPACK_MAX_ID, "%s", ordered[i]);
        if (prev[0] && strcmp(prev, ordered[i]) == 0) s_mini_index = i;
    }
    if (s_mini_count == 0) s_mini_index = 0;
    s_mini_loaded = true;
    snprintf(s_mini_order_applied, sizeof(s_mini_order_applied), "%s", g_settings.mini_order);
}

static const char *mini_current_id(void)
{
    if (!s_mini_loaded) mini_reload();
    if (s_mini_count <= 0) return "";
    if (s_mini_index < 0 || s_mini_index >= s_mini_count) s_mini_index = 0;
    return s_mini_ids[s_mini_index];
}

static bool mini_id_known(const char *id)
{
    if (!id || !id[0]) return false;
    for (int i = 0; i < s_mini_count; ++i) {
        if (strcmp(s_mini_ids[i], id) == 0) return true;
    }
    return false;
}

static const char *screen_face_id(void)
{
    if (s_carousel_open) return "";
    if (s_screen == DEV_SCREEN_CLOCK)
        return mini_id_known(g_settings.face_id) ? "classic" : g_settings.face_id;
    if (s_screen == DEV_SCREEN_MINI) return mini_current_id();
    if (s_screen == DEV_SCREEN_WEATHER) return g_settings.weather_face_id;
    return "";
}

/* ---- device screens -------------------------------------------------- */

static void draw_carousel_contents(int band_y)
{
    int count = screen_visible_count();
    if (s_carousel_index >= count) s_carousel_index = (uint8_t)(count - 1);
    uint8_t screen = screen_visible_at(s_carousel_index);
    const win95_icon_t *ic = WIN95_SCREEN_ICONS[screen];
    const int scale = 4;
    const int iw = ic->w * scale;
    const int ix = (LCD_H_RES - iw) / 2, iy = 30;

    centered_text_6x8(8, i18n_get(I18N_SCREENS), 1, COL_TEXT);
    if (!theme_draw_carousel_icon((int)screen, ix, iy, scale)) {
        for (int j = 0; j < ic->w * ic->h; ++j) {
            int py = iy + (j / ic->w) * scale;
            if (py + scale <= band_y || py >= band_y + DISPLAY_BAND_HEIGHT) continue;
            uint8_t v = (j & 1) ? (ic->px[j / 2] & 15) : (ic->px[j / 2] >> 4);
            if (v == 0 || v > ic->pal_count) continue;
            display_fill_rect(ix + (j % ic->w) * scale, py, scale, scale, ic->pal[v - 1]);
        }
    }
    const char *label = i18n_get((i18n_id_t)(I18N_SCREEN_CLOCK + screen));
    int lw = display_text_width_6x8(label, 3);
    display_draw_text_6x8((LCD_H_RES - lw) / 2, 168, label, 3, COL_TEXT);
    int x0 = 120 - (count - 1) * 7;
    for (int i = 0; i < count; ++i)
        fill_circle565(x0 + i * 14, 210, 3,
                       i == s_carousel_index ? COL_TEXT : RGB565(0, 52, 52));
    centered_text_6x8(221, i18n_get(I18N_HINT_CAROUSEL), 1, COL_TEXT);
}

static void draw_weather_screen(uint32_t ms)
{
    uint16_t step = (uint16_t)(ms / 150);
    s_weather_step_drawn = step;
    const int value_scale = theme_font_size(THEME_FONT_VALUE);
    const int label_scale = theme_font_size(THEME_FONT_LABEL);
    const int hint_scale = theme_font_size(THEME_FONT_HINT);
    weather_info_t wx;
    bool wok = g_settings.weather_on && weather_get(&wx) && wx.valid;
    centered_text_6x8(6, i18n_get(I18N_WX_WEATHER), hint_scale, COL_MUTED);
    if (!wok) {
        centered_text(95, "--°", 5, COL_TEXT);
        centered_text_6x8(160, i18n_get(I18N_CONNECTING), hint_scale, COL_MUTED);
        return;
    }
    const time_t now = time(NULL);
    bool valid_time = time_is_valid(now);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    bool day = valid_time ? (tm_now.tm_hour >= 6 && tm_now.tm_hour < 19) : true;
    if (s_weather_view == 0) {
        flip_weather_icon_draw(72, 22, 4, wx.code, day, step);
        char t[16];
        snprintf(t, sizeof(t), "%d°", (int)lroundf(weather_display_temp(wx.temp_c)));
        int tw = display_text_width_6x8(t, value_scale);
        display_draw_text_6x8(120 - tw / 2, 120, t, value_scale, COL_TEXT);
        centered_text_6x8(176, weather_describe(wx.code), label_scale, COL_TEXT);
        char hl[40];
        snprintf(hl, sizeof(hl), "%s %d°  %s %d°",
                 i18n_get(I18N_HIGH), (int)lroundf(weather_display_temp(wx.tmax[0])),
                 i18n_get(I18N_LOW), (int)lroundf(weather_display_temp(wx.tmin[0])));
        centered_text_6x8(201, hl, hint_scale, COL_MUTED);
        if (g_settings.weather_city[0])
            centered_text_6x8(217, g_settings.weather_city, hint_scale, COL_MUTED);
    } else if (s_weather_view == 1) {
        centered_text_6x8(30, "6H", hint_scale, COL_MUTED);
        int n = wx.hour_count < WEATHER_HOURS ? wx.hour_count : WEATHER_HOURS;
        for (int i = 0; i < n; ++i) {
            int x = 20 + i * 40;
            int hw = display_text_width_6x8(wx.hour[i], hint_scale);
            display_draw_text_6x8(x - hw / 2, 62, wx.hour[i], hint_scale, COL_MUTED);
            flip_weather_icon_draw(x - 12, 80, 1, wx.hcode[i], day, step);
            char t[10];
            snprintf(t, sizeof(t), "%d°", (int)lroundf(weather_display_temp(wx.htemp[i])));
            int tw = display_text_width_6x8(t, label_scale);
            display_draw_text_6x8(x - tw / 2, 116, t, label_scale, COL_TEXT);
        }
        if (n == 0) centered_text_6x8(120, i18n_get(I18N_CONNECTING), hint_scale, COL_MUTED);
    } else {
        centered_text_6x8(30, "3D", hint_scale, COL_MUTED);
        for (int i = 0; i < WEATHER_DAYS; ++i) {
            int x = 40 + i * 80;
            char d[8] = "--";
            if (strlen(wx.day[i]) == 10)
                snprintf(d, sizeof(d), "%c%c.%c%c", wx.day[i][8], wx.day[i][9],
                         wx.day[i][5], wx.day[i][6]);
            int dw = display_text_width_6x8(d, hint_scale);
            display_draw_text_6x8(x - dw / 2, 62, d, hint_scale, COL_MUTED);
            flip_weather_icon_draw(x - 12, 80, 1, wx.dcode[i], day, step);
            char hi[10], lo[10];
            snprintf(hi, sizeof(hi), "%d°", (int)lroundf(weather_display_temp(wx.tmax[i])));
            snprintf(lo, sizeof(lo), "%d°", (int)lroundf(weather_display_temp(wx.tmin[i])));
            int hw = display_text_width_6x8(hi, label_scale);
            display_draw_text_6x8(x - hw / 2, 116, hi, label_scale, COL_TITLE);
            int lw = display_text_width_6x8(lo, label_scale);
            display_draw_text_6x8(x - lw / 2, 139, lo, label_scale, COL_MUTED);
        }
    }
    for (int i = 0; i < 3; ++i) {
        int dx = 108 + i * 12;
        fill_circle565(dx, 231, 3, i == s_weather_view ? COL_TEXT : COL_LINE);
    }
}

static void draw_settings_screen(uint32_t ms)
{
    s_settings_step_drawn = (uint16_t)(ms / 70);
    centered_text_6x8(8, i18n_get(I18N_SCREEN_SETTINGS), theme_font_size(THEME_FONT_TITLE), COL_TEXT);
    int bounce = (int)(fabsf(sinf((float)ms * 0.0062831853f)) * 18.0f);
    draw_tomato_rows(TOMATE_FELIZ, 88, 48 - bounce, 4);
    char ip[16] = "";
    if (wifi_is_connected() && wifi_get_ip(ip, sizeof(ip))) {
        centered_text(133, ip, 2, COL_GREEN);
        char url[40];
        snprintf(url, sizeof(url), "http://%s/", ip);
        centered_text_6x8(158, url, theme_font_size(THEME_FONT_HINT), COL_MUTED);
        centered_text_6x8(177, i18n_get(I18N_OTA_READY), theme_font_size(THEME_FONT_HINT), COL_TEXT);
    } else {
        centered_text_6x8(142, i18n_get(I18N_CONNECTING), theme_font_size(THEME_FONT_HINT), COL_MUTED);
    }
}

static void boot_splash_draw(void)
{
    const uint16_t sky_top = RGB565(4, 20, 76);
    const uint16_t sky_bottom = RGB565(0, 128, 164);
    const win95_icon_t *ic = &WIN95_LOGO;
    const int scale = 4;
    const int iw = ic->w * scale;
    const int ix = (LCD_H_RES - iw) / 2, iy = 28;
    for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
        display_begin_band(y);
        for (int yy = 0; yy < DISPLAY_BAND_HEIGHT; ++yy) {
            int gy = y + yy;
            display_fill_rect(0, gy, LCD_H_RES, 1, mix565(sky_top, sky_bottom, gy * 16 / LCD_V_RES));
        }
        for (int j = 0; j < ic->w * ic->h; ++j) {
            int py = iy + (j / ic->w) * scale;
            if (py + scale <= y || py >= y + DISPLAY_BAND_HEIGHT) continue;
            uint8_t v = (j & 1) ? (ic->px[j / 2] & 15) : (ic->px[j / 2] >> 4);
            if (v == 0 || v > ic->pal_count) continue;
            display_fill_rect(ix + (j % ic->w) * scale, py, scale, scale, ic->pal[v - 1]);
        }
        centered_text_6x8(166, "Windows 95", 2, COL_TEXT);
        centered_text_6x8(204, "Pomodoro", 1, COL_TEXT);
        display_flush();
    }
}

static void render_ui(void)
{
    time_t now = time(NULL);
    pomo_snapshot_t snap;
    pomodoro_snapshot(&snap);
    uint32_t ms = (uint32_t)now_ms();
    const char *want = screen_face_id();
    bool use_pack = want[0] && facepack_active() &&
                    strcmp(facepack_active_id(), want) == 0;
    const bool clock = !s_carousel_open && s_screen == DEV_SCREEN_CLOCK;
    const bool focus = !s_carousel_open && s_screen == DEV_SCREEN_FOCUS;
    const bool mini = !s_carousel_open && s_screen == DEV_SCREEN_MINI;
    const bool weather = !s_carousel_open && s_screen == DEV_SCREEN_WEATHER;
    const bool settings = !s_carousel_open && s_screen == DEV_SCREEN_SETTINGS;
    if (use_pack && ((weather && facepack_active_kind() != FACEPACK_KIND_WEATHER) ||
                     (clock && facepack_active_kind() != FACEPACK_KIND_CLOCK) ||
                     (mini && facepack_active_kind() != FACEPACK_KIND_APP)))
        use_pack = false;
    const bool flip_bg = clock && strcmp(g_settings.face_id, "flip") == 0;
    for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
        display_begin_band(y);
        display_clear(s_carousel_open ? COL_WIN95_TEAL :
                      use_pack ? facepack_bg() :
                      weather ? COL_WX_BG :
                      (focus || flip_bg) ? COL_POMO_BG : COL_BG);
        if (s_carousel_open) {
            draw_carousel_contents(y);
        } else if (clock) {
            if (use_pack) facepack_draw();
            else if (strcmp(g_settings.face_id, "neon") == 0) draw_neon_contents(now);
            else if (strcmp(g_settings.face_id, "flip") == 0) flip_face_render(now, y);
            else draw_ui_contents(now);
        } else if (focus) {
            draw_pomodoro_contents(&snap);
        } else if (mini) {
            if (use_pack) facepack_draw();
            else centered_text_6x8(118, i18n_get(I18N_NO_MINI), 1, COL_MUTED);
        } else if (weather) {
            if (use_pack) facepack_draw();
            else draw_weather_screen(ms);
        } else if (settings) {
            draw_settings_screen(ms);
        }
        display_flush();
    }
}

/* ------------------------------------------------------------------ */
/* SETUP mode screen: only the QR image from LittleFS                  */
/* ------------------------------------------------------------------ */

#define QR_W 240
#define QR_H 240
#define QR_STRIDE (QR_W / 8)

static uint8_t *s_qr;

static bool load_qr_from_storage(void)
{
    FILE *f = fopen(STORAGE_QR_PATH, "rb");
    if (!f) {
        ESP_LOGE(TAG, "cannot open %s", STORAGE_QR_PATH);
        return false;
    }
    size_t bytes = (size_t)QR_STRIDE * QR_H;
    uint8_t *buf = malloc(bytes);
    if (!buf) { fclose(f); return false; }
    size_t n = fread(buf, 1, bytes, f);
    fclose(f);
    if (n != bytes) {
        ESP_LOGE(TAG, "bad QR image size %u (wanted %u)", (unsigned)n, (unsigned)bytes);
        free(buf);
        return false;
    }
    s_qr = buf;
    return true;
}

static void render_setup_screen(void)
{
    if (load_qr_from_storage()) {
        for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
            display_begin_band(y);
            display_clear(0x0000);
            /* The file is a full 240x240 1bpp bitmap: 1 = white module,
             * 0 = black. Red text is drawn over it by the firmware. */
            display_draw_mono(0, 0, s_qr, QR_W, QR_H, QR_STRIDE, 0x0000, 0xFFFF);
            centered_text(4, "POMODORO", 2, COL_TITLE);
            centered_text(211, "http://192.168.4.1", 1, COL_TITLE);
            centered_text(226, "Pomodoro-Setup  pomodoro", 1, COL_TITLE);
            display_flush();
        }
        free(s_qr);
        s_qr = NULL;
        ESP_LOGI(TAG, "setup QR screen drawn from %s", STORAGE_QR_PATH);
        return;
    }

    /* Extremely unlikely fallback if LittleFS/QR file is missing. */
    ESP_LOGE(TAG, "QR image unavailable; showing text instructions");
    for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
        display_begin_band(y);
        display_clear(COL_BG);
        const char *wifi_title = i18n_get(I18N_WIFI_SETUP);
        centered_text(40, wifi_title,
                      display_text_width(wifi_title, 3) <= LCD_H_RES ? 3 : 2, COL_AMBER);
        centered_text(100, "Pomodoro-Setup", 2, COL_TEXT);
        char passline[96];
        snprintf(passline, sizeof(passline), "%s: pomodoro", i18n_get(I18N_PASS));
        centered_text(126, passline,
                      display_text_width(passline, 2) <= LCD_H_RES ? 2 : 1, COL_MUTED);
        centered_text(170, "http://192.168.4.1", 2, COL_TITLE);
        display_flush();
    }
}

/* ------------------------------------------------------------------ */
/* SNTP                                                                */
/* ------------------------------------------------------------------ */

static bool s_sntp_started;

static void sntp_sync_cb(struct timeval *tv)
{
    if (tv) {
        struct tm t;
        time_t sec = (time_t)tv->tv_sec;
        localtime_r(&sec, &t);
        char buf[32];
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &t);
        ESP_LOGI(TAG, "SNTP time sync: %s", buf);
    }
}

static void start_sntp(void)
{
    if (s_sntp_started) return;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        2, ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.google.com"));
    cfg.wait_for_sync = false;
    cfg.sync_cb = sntp_sync_cb;
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_sntp_init: %s", esp_err_to_name(err));
        return;
    }
    s_sntp_started = true;
    ESP_LOGI(TAG, "SNTP started (pool.ntp.org, time.google.com)");
}

/* ------------------------------------------------------------------ */
/* OTA rollback confirmation                                           */
/* ------------------------------------------------------------------ */

static void confirm_running_app(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (!run) return;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(run, &st) == ESP_OK &&
        st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "OTA image in '%s' confirmed; rollback cancelled", run->label);
        } else {
            ESP_LOGE(TAG, "esp_ota_mark_app_valid_cancel_rollback: %s", esp_err_to_name(err));
        }
    }
}

/* ------------------------------------------------------------------ */
/* NVS                                                                 */
/* ------------------------------------------------------------------ */

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase (%s); recreating", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

/* ------------------------------------------------------------------ */

void app_main(void)
{
    ESP_LOGI(TAG, "Pomodoro v%s starting", POMO_VERSION);

    init_nvs();
    settings_init();
    theme_init();
    s_screen = g_settings.boot_screen < DEV_SCREEN_COUNT
               ? g_settings.boot_screen : DEV_SCREEN_CLOCK;
    if (!screen_is_visible(s_screen)) s_screen = screen_visible_at(0);

    /* Mount LittleFS and, on the very first boot after the OTA, write the
     * default HTML + QR from the embedded bootstrap copies. The active theme
     * must be loaded before drawing the boot screen. */
    const bool storage_ok = storage_init();
    if (!storage_ok) {
        ESP_LOGE(TAG, "LittleFS / assets unavailable; continuing with fallbacks");
    }
    theme_ensure_dir();
    if (g_settings.theme_id[0]) theme_reload();

    ESP_ERROR_CHECK(display_init());
    display_set_backlight(g_settings.brightness);
    const uint32_t splash_started_ms = (uint32_t)now_ms();
    if (!theme_draw_boot_bmp()) boot_splash_draw();

    setenv("TZ", POMO_TZ, 1);
    tzset();
    pomodoro_init();
    appdata_init();

    const bool force_setup = (s_setup_magic == POMO_RTC_MAGIC && s_setup_requested);
    s_setup_requested = 0;
    s_setup_magic = 0;
    if (force_setup) {
        ESP_LOGI(TAG, "SETUP mode requested before reset");
    }

    mini_reload();
    if (mini_id_known(g_settings.face_id)) {
        ESP_LOGW(TAG, "face_id '%s' is a miniapp; resetting clock face to classic",
                 g_settings.face_id);
        snprintf(g_settings.face_id, sizeof(g_settings.face_id), "%s", "classic");
        settings_save();
    }

    const bool touch_ok = touch_init();
    if (!touch_ok) {
        ESP_LOGW(TAG, "touch pad unavailable; carousel and tap controls disabled");
    }

    if (s_saved_time_magic == POMO_RTC_MAGIC && time_is_valid(s_saved_time)) {
        struct timeval tv = { .tv_sec = s_saved_time, .tv_usec = 0 };
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "restored clock from RTC memory");
    }

    ESP_ERROR_CHECK(wifi_init(force_setup));
    const bool web_ok = (web_start() == ESP_OK);
    if (!web_ok) {
        ESP_LOGE(TAG, "web server failed to start; OTA/panel unavailable");
    }
    weather_init();
    facepack_data_init();

    /* A freshly OTA-updated image boots in PENDING_VERIFY. Confirm it as soon
     * as the essentials are up; otherwise the bootloader rolls it back on the
     * next reset. */
    if (storage_ok && web_ok) {
        confirm_running_app();
    }

    uint32_t splash_elapsed = (uint32_t)now_ms() - splash_started_ms;
    const uint32_t boot_ms = theme_boot_ms();
    if (splash_elapsed < boot_ms) {
        vTaskDelay(pdMS_TO_TICKS(boot_ms - splash_elapsed));
    }
    /* Full-frame buffer temporarily disabled: after adding multi-query
     * selectors it leaves too little contiguous heap for facepack
     * listing/upload (Web returns "out of memory for parser"). */
    /* display_try_full_frame(); */

    if (wifi_in_setup_mode()) {
        ESP_LOGI(TAG, "SETUP mode: AP '%s' (%s), QR on screen, page http://%s/",
                 POMO_AP_SSID, POMO_AP_PASS, POMO_AP_IP);
        captive_portal_start();
        render_setup_screen();
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }

    ESP_LOGI(TAG, "CLOCK mode ready");

    time_t last_drawn = (time_t)-1;
    uint32_t last_second = 0;
    uint32_t last_anim_ms = 0;
    int last_applied_brightness = g_settings.brightness;
    int64_t disconnected_since_ms = -1;

    for (;;) {
        wifi_loop();
        pomodoro_tick();
        int visible_count = screen_visible_count();
        if (!s_carousel_open && !screen_is_visible(s_screen))
            s_screen = screen_visible_at(0);
        if (s_carousel_open && s_carousel_index >= visible_count)
            s_carousel_index = (uint8_t)(visible_count - 1);
        if (s_screen_request != 0xFF) {
            uint8_t req = s_screen_request;
            s_screen_request = 0xFF;
            if (req < DEV_SCREEN_COUNT && screen_is_visible(req)) {
                s_screen = req;
                s_carousel_open = false;
                if (req == DEV_SCREEN_MINI) mini_reload();
                if (req == DEV_SCREEN_WEATHER) s_weather_view = 0;
                last_second = 0xFFFFFFFFu;
                ESP_LOGI(TAG, "screen switched from web: %u", (unsigned)req);
            }
        }
        if (s_mini_loaded &&
            strcmp(g_settings.mini_order, s_mini_order_applied) != 0)
            mini_reload();

        if (wifi_is_connected()) {
            start_sntp();
            disconnected_since_ms = -1;
        } else {
            if (disconnected_since_ms < 0) {
                disconnected_since_ms = now_ms();
            } else if (now_ms() - disconnected_since_ms >= 300000) {
                ESP_LOGW(TAG, "no Wi-Fi connection for 5 min; entering SETUP mode");
                app_request_setup();
            }
        }

        int want_brightness = settings_effective_brightness();
        if (want_brightness != last_applied_brightness) {
            display_set_backlight(want_brightness);
            last_applied_brightness = want_brightness;
        }

        if (touch_ok) {
            int tev = touch_poll();
            if (tev & POMO_TOUCH_LONG) {
                if (s_carousel_open) {
                    s_screen = screen_visible_at(s_carousel_index);
                    s_carousel_open = false;
                    if (s_screen == DEV_SCREEN_MINI) mini_reload();
                    if (s_screen == DEV_SCREEN_WEATHER) s_weather_view = 0;
                    ESP_LOGI(TAG, "screen chosen: %u", (unsigned)s_screen);
                } else {
                    s_carousel_open = true;
                    int pos = screen_visible_pos(s_screen);
                    s_carousel_index = (uint8_t)(pos >= 0 ? pos : 0);
                    ESP_LOGI(TAG, "screen carousel opened");
                }
                last_second = 0xFFFFFFFFu;
            } else if (tev & POMO_TOUCH_TAP) {
                if (s_carousel_open) {
                    s_carousel_index = (uint8_t)((s_carousel_index + 1u) % visible_count);
                } else if (s_screen == DEV_SCREEN_CLOCK) {
                    g_settings.focus_hide = g_settings.focus_hide ? 0 : 1;
                    settings_save();
                    ESP_LOGI(TAG, "clock tap: focus pill -> %s",
                             g_settings.focus_hide ? "humidity" : "daily goal");
                } else if (s_screen == DEV_SCREEN_FOCUS) {
                    pomodoro_command(POMO_CMD_TOGGLE);
                    ESP_LOGI(TAG, "focus screen tap: toggle timer");
                } else if (s_screen == DEV_SCREEN_MINI) {
                    if (s_mini_count > 0)
                        s_mini_index = (s_mini_index + 1) % s_mini_count;
                    ESP_LOGI(TAG, "mini app -> %d/%d: %s", s_mini_index + 1,
                             s_mini_count, s_mini_count ? mini_current_id() : "-");
                } else if (s_screen == DEV_SCREEN_WEATHER) {
                    s_weather_view = (uint8_t)((s_weather_view + 1) % 3);
                }
                last_second = 0xFFFFFFFFu; /* force a redraw */
            }
        }
        facepack_sync(screen_face_id());
        if (!s_carousel_open && s_screen == DEV_SCREEN_MINI &&
            facepack_pages_tick())
            last_second = 0xFFFFFFFFu;

        time_t now = time(NULL);
        if (time_is_valid(now)) {
            s_saved_time = now;
            s_saved_time_magic = POMO_RTC_MAGIC;
        }

        /* Redraw when the wall-clock second changes. While a Pomodoro phase is
         * running redraw twice a second (ring); the end-of-phase celebration
         * uses the original 6-frame / 160 ms tomato animation. */
        pomo_snapshot_t anim_snap;
        pomodoro_snapshot(&anim_snap);
        uint32_t ms_now = (uint32_t)now_ms();
        bool focus_visible = !s_carousel_open && s_screen == DEV_SCREEN_FOCUS;
        bool weather_visible = !s_carousel_open && s_screen == DEV_SCREEN_WEATHER;
        bool settings_visible = !s_carousel_open && s_screen == DEV_SCREEN_SETTINGS;
        bool anim_active = focus_visible &&
                           anim_snap.phase != POMO_PHASE_IDLE && anim_snap.running;
        bool celebrating = focus_visible && anim_snap.celebrate &&
                           anim_snap.phase != POMO_PHASE_IDLE;
        bool flip_visible = !s_carousel_open && s_screen == DEV_SCREEN_CLOCK &&
                            strcmp(g_settings.face_id, "flip") == 0;
        if (!flip_visible) flip_face_leave();
        bool flip_anim = flip_visible && flip_face_animating();
        bool flip_weather_due = flip_visible && flip_face_weather_due();
        bool weather_tick = weather_visible &&
                            (uint16_t)(ms_now / 150) != s_weather_step_drawn;
        bool settings_tick = settings_visible &&
                             (uint16_t)(ms_now / 70) != s_settings_step_drawn;
        uint32_t anim_gap = celebrating ? 100u : 500u;
        bool anim_tick = (anim_active || celebrating) &&
                         (uint32_t)(ms_now - last_anim_ms) >= anim_gap;
        uint32_t sec = (uint32_t)(now_ms() / 1000);
        if (now != last_drawn || sec != last_second || anim_tick || flip_anim ||
            flip_weather_due || weather_tick || settings_tick) {
            render_ui();
            last_drawn = now;
            last_second = sec;
            if (anim_active || celebrating) last_anim_ms = ms_now;
        }
        if (flip_visible && flip_face_animating()) vTaskDelay(0); /* yield; transfer + render pace it */
        else if (weather_visible || settings_visible) vTaskDelay(pdMS_TO_TICKS(50));
        else vTaskDelay(pdMS_TO_TICKS(100));
    }
}
