/* Host-only preview harness: includes the real main.c and uses stubs for the
 * board/weather/WiFi. It is not part of the firmware build. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include "../../main/main.c"
#include "../../main/font8x8.h"
#include "../../main/font6x8.h"

pomo_settings_t g_settings;
static uint16_t fb[240 * 240];
static int host_band_y;
static int64_t host_us = 2000000000LL;
static weather_info_t host_wx;
static pomo_snapshot_t host_snap;
static bool host_wifi = true;

int64_t esp_timer_get_time(void) { return host_us; }

void display_begin_band(int y) { host_band_y = y; }

void display_clear(uint16_t c)
{
    for (int y = host_band_y; y < host_band_y + 16; ++y)
        for (int x = 0; x < 240; ++x) fb[y * 240 + x] = c;
}

void display_fill_rect(int x, int y, int w, int h, uint16_t c)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < host_band_y ? host_band_y : y;
    int x1 = x + w, y1 = y + h;
    if (x1 > 240) x1 = 240;
    if (y1 > host_band_y + 16) y1 = host_band_y + 16;
    for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx) fb[yy * 240 + xx] = c;
}

void display_flush(void) {}

static uint32_t hnext(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    uint32_t cp = 0xFFFD;
    int n = 1;
    if (p[0] < 0x80) { cp = p[0]; n = 1; }
    else if ((p[0] & 0xE0) == 0xC0) {
        cp = ((uint32_t)(p[0] & 31) << 6) | (p[1] & 63); n = 2;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = ((uint32_t)(p[0] & 15) << 12) | ((uint32_t)(p[1] & 63) << 6) | (p[2] & 63); n = 3;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = ((uint32_t)(p[0] & 7) << 18) | ((uint32_t)(p[1] & 63) << 12) |
             ((uint32_t)(p[2] & 63) << 6) | (p[3] & 63); n = 4;
    }
    *pp = p + n;
    return cp;
}

void display_draw_text(int x, int y, const char *t, int sc, uint16_t c)
{
    if (!t || sc < 1) return;
    const unsigned char *p = (const unsigned char *)t;
    int cx = x;
    while (*p) {
        uint32_t cp = hnext(&p);
        if (cp < 0x20) cp = '?';
        const font8x8_glyph_t *g = font8x8_find((uint16_t)cp);
        if (!g) g = font8x8_find('?');
        for (int ry = 0; ry < 8; ++ry)
            for (int rx = 0; rx < 8; ++rx)
                if (g->rows[ry] & (1u << rx))
                    display_fill_rect(cx + rx * sc, y + ry * sc, sc, sc, c);
        cx += 8 * sc;
    }
}

int display_text_width(const char *t, int sc)
{
    if (!t || sc < 1) return 0;
    int n = 0;
    const unsigned char *p = (const unsigned char *)t;
    while (*p) { hnext(&p); ++n; }
    return n * 8 * sc;
}

int display_text_width_6x8(const char *t, int sc)
{
    if (!t || sc < 1) return 0;
    int n = 0;
    const unsigned char *p = (const unsigned char *)t;
    while (*p) { if (utf8ToCp437(&p)) ++n; }
    return n ? n * 6 * sc - sc : 0;
}

void display_draw_text_6x8(int x, int y, const char *t, int sc, uint16_t c)
{
    if (!t || sc < 1) return;
    const unsigned char *p = (const unsigned char *)t;
    int cx = x;
    while (*p) {
        const uint16_t code = utf8ToCp437(&p);
        if (!code) continue;
        const uint8_t *g = font6x8_glyph(code);
        if (!g) continue;
        for (int col = 0; col < 5; ++col) {
            for (int row = 0; row < 8; ++row) {
                if (g[col] & (1u << row))
                    display_fill_rect(cx + col * sc, y + row * sc, sc, sc, c);
            }
        }
        cx += 6 * sc;
    }
}

void display_draw_mono(int x, int y, const uint8_t *bits, int w, int h, int stride,
                       uint16_t c0, uint16_t c1)
{
    (void)x; (void)y; (void)bits; (void)w; (void)h; (void)stride; (void)c0; (void)c1;
}

bool weather_get(weather_info_t *o) { *o = host_wx; return host_wx.valid; }

const char *weather_describe(int code)
{
    if (code == 0) return i18n_get(I18N_WX_CLEAR);
    if (code <= 2) return i18n_get(I18N_WX_PARTLY);
    if (code == 3) return i18n_get(I18N_WX_CLOUDY);
    if (code == 45 || code == 48) return i18n_get(I18N_WX_FOG);
    if (code >= 51 && code <= 57) return i18n_get(I18N_WX_DRIZZLE);
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return i18n_get(I18N_WX_RAIN);
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return i18n_get(I18N_WX_SNOW);
    if (code >= 95) return i18n_get(I18N_WX_THUNDER);
    return i18n_get(I18N_WX_CLOUDY);
}

float weather_display_temp(float c) { return c; }
const char *weather_unit_symbol(void) { return "°C"; }
bool weather_rain_expected(void) { return false; }
bool wifi_is_connected(void) { return host_wifi; }
bool wifi_get_ip(char *out, size_t n)
{
    if (!host_wifi) return false;
    snprintf(out, n, "192.168.1.101");
    return true;
}
void wifi_get_ssid(char *out, size_t n) { snprintf(out, n, "HomeWiFi"); }
void pomodoro_snapshot(pomo_snapshot_t *out) { *out = host_snap; }
void pomodoro_command(pomo_cmd_t c) { (void)c; }
bool facepack_active(void) { return false; }
const char *facepack_active_id(void) { return ""; }
uint16_t facepack_bg(void) { return 0; }
void facepack_draw(void) {}
int facepack_list(facepack_entry_t *out, int max) { (void)out; (void)max; return 0; }
bool facepack_is_builtin(const char *id) { (void)id; return true; }
void facepack_sync(const char *id) { (void)id; }
void facepack_reload(void) {}
void facepack_data_init(void) {}
bool facepack_pages_tick(void) { return false; }
void vTaskDelay(uint32_t t) { (void)t; }
void esp_restart(void) {}
char *esp_err_to_name(esp_err_t e) { (void)e; return ""; }

/* Stubs for the discarded app_main/other firmware paths. */
esp_err_t nvs_flash_init(void) { return 0; }
esp_err_t nvs_flash_erase(void) { return 0; }
void settings_init(void) {}
bool settings_save(void) { return true; }
int settings_effective_brightness(void) { return 100; }
esp_err_t display_init(void) { return 0; }
void display_set_backlight(int p) { (void)p; }
void pomodoro_init(void) {}
void pomodoro_tick(void) {}
void appdata_init(void) {}
bool storage_init(void) { return true; }
bool touch_init(void) { return true; }
int touch_poll(void) { return 0; }
int wifi_init(bool force_setup) { (void)force_setup; return 0; }
void wifi_loop(void) {}
bool wifi_in_setup_mode(void) { return false; }
int web_start(void) { return 0; }
void weather_init(void) {}
void captive_portal_start(void) {}
void theme_init(void) {}
void theme_ensure_dir(void) {}
bool theme_ensure_active(void) { return true; }
bool theme_reload(void) { return true; }
uint32_t theme_boot_ms(void) { return 5000; }
bool theme_draw_boot_bmp(void) { return false; }
bool theme_draw_carousel_icon(int screen, int x, int y, int scale)
{ (void)screen; (void)x; (void)y; (void)scale; return false; }
uint8_t theme_font_size(theme_font_role_t role)
{
    static const uint8_t sizes[] = {5, 2, 2, 2, 7, 1};
    return (role >= 0 && role < THEME_FONT_COUNT) ? sizes[role] : 1;
}
uint16_t theme_color(theme_color_id_t id)
{
    switch (id) {
    case THEME_COLOR_BG: return RGB565(11, 15, 20);
    case THEME_COLOR_TEXT: return RGB565(236, 231, 220);
    case THEME_COLOR_MUTED: return RGB565(125, 143, 162);
    case THEME_COLOR_ACCENT: return RGB565(255, 90, 71);
    case THEME_COLOR_CARD: return RGB565(19, 28, 39);
    case THEME_COLOR_LINE: return RGB565(38, 52, 66);
    case THEME_COLOR_GREEN: return RGB565(90, 200, 137);
    case THEME_COLOR_AMBER: return RGB565(255, 180, 100);
    case THEME_COLOR_CYAN: return RGB565(0, 220, 255);
    case THEME_COLOR_MAGENTA: return RGB565(255, 45, 155);
    case THEME_COLOR_POMO_BG: return RGB565(0, 0, 0);
    case THEME_COLOR_POMO_DIM: return RGB565(30, 30, 34);
    case THEME_COLOR_POMO_MUTED: return RGB565(125, 125, 135);
    case THEME_COLOR_POMO_TEXT: return RGB565(242, 242, 242);
    case THEME_COLOR_POMO_SHORT: return RGB565(62, 207, 122);
    case THEME_COLOR_POMO_LONG: return RGB565(79, 141, 255);
    case THEME_COLOR_WX_BG: return RGB565(6, 16, 28);
    case THEME_COLOR_WIN95_TEAL: return RGB565(0, 84, 84);
    case THEME_COLOR_FLIP_BG: return 0x0000;
    case THEME_COLOR_FLIP_CARD: return RGB565(22, 22, 26);
    case THEME_COLOR_FLIP_TEXT: return RGB565(242, 242, 242);
    case THEME_COLOR_FLIP_MUTED: return RGB565(125, 125, 135);
    case THEME_COLOR_FLIP_SHORT: return RGB565(62, 207, 122);
    case THEME_COLOR_FLIP_TOP: return RGB565(46, 46, 52);
    case THEME_COLOR_FLIP_BOTTOM: return RGB565(37, 37, 42);
    case THEME_COLOR_FLIP_FG: return RGB565(244, 242, 234);
    default: return 0;
    }
}
const esp_partition_t *esp_ota_get_running_partition(void) { return 0; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *s)
{ (void)p; (void)s; return 0; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { return 0; }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *cfg) { (void)cfg; return 0; }
int setenv(const char *name, const char *value, int overwrite)
{ (void)name; (void)value; (void)overwrite; return 0; }
int settimeofday(const struct timeval *tv, const void *tz) { (void)tv; (void)tz; return 0; }

static void write_ppm(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path),
             "E:/Install/ESP/Pomoodoro/firmware/tools/host_ui_preview/out/%s.ppm", name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n240 240\n255\n");
    for (int i = 0; i < 240 * 240; ++i) {
        uint16_t c = fb[i];
        unsigned char rgb[3] = {
            (unsigned char)(((c >> 11) & 31) * 255 / 31),
            (unsigned char)(((c >> 5) & 63) * 255 / 63),
            (unsigned char)((c & 31) * 255 / 31)
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void frame(const char *name) { render_ui(); write_ppm(name); }

static void setup_weather(void)
{
    memset(&host_wx, 0, sizeof(host_wx));
    host_wx.valid = true;
    host_wx.temp_c = -3.4f;
    host_wx.code = 1;
    host_wx.humidity = 67;
    host_wx.tmax[0] = 1.2f; host_wx.tmin[0] = -5.3f;
    host_wx.tmax[1] = 0.4f; host_wx.tmin[1] = -6.1f;
    host_wx.tmax[2] = -1.8f; host_wx.tmin[2] = -8.0f;
    host_wx.dcode[0] = 1; host_wx.dcode[1] = 3; host_wx.dcode[2] = 71;
    strcpy(host_wx.day[0], "2026-12-25");
    strcpy(host_wx.day[1], "2026-12-26");
    strcpy(host_wx.day[2], "2026-12-27");
    host_wx.hour_count = 6;
    const char *hrs[6] = {"12:00", "13:00", "14:00", "15:00", "16:00", "17:00"};
    float ht[6] = {-3.4f, -2.8f, -2.1f, -2.9f, -3.8f, -4.4f};
    int hc[6] = {1, 1, 2, 3, 71, 71};
    for (int i = 0; i < 6; ++i) {
        strcpy(host_wx.hour[i], hrs[i]);
        host_wx.htemp[i] = ht[i];
        host_wx.hcode[i] = hc[i];
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    memset(&g_settings, 0, sizeof(g_settings));
    g_settings.brightness = 100;
    g_settings.work_min = 25;
    g_settings.short_min = 5;
    g_settings.long_min = 15;
    g_settings.long_every = 4;
    g_settings.auto_start = 1;
    g_settings.daily_goal = 8;
    strcpy(g_settings.face_id, "flip");
    g_settings.weather_on = 1;
    g_settings.language = I18N_RU;
    strcpy(g_settings.weather_city, "Москва");
    g_settings.weather_lat_e4 = 557558;
    g_settings.weather_lon_e4 = 376173;
    g_settings.boot_screen = 0;
    g_settings.hour12 = 0;
    g_settings.focus_hide = 0;
    for (int i = 0; i < 5; ++i) g_settings.screen_order[i] = (uint8_t)i;
    g_settings.screen_hidden = 0;
    g_settings.mini_order[0] = '\0';

    setup_weather();
    memset(&host_snap, 0, sizeof(host_snap));
    host_us = 2000000000LL;
    boot_splash_draw();
    write_ppm("boot_splash");

    s_carousel_open = true;
    s_carousel_index = 0;
    s_screen = DEV_SCREEN_CLOCK;
    frame("carousel_clock");
    s_carousel_index = 4;
    frame("carousel_settings_icon");

    s_carousel_open = false;
    s_screen = DEV_SCREEN_FOCUS;
    host_snap.phase = POMO_PHASE_IDLE;
    host_snap.running = false;
    host_snap.cycle_done = 0;
    host_snap.today_count = 2;
    frame("focus_idle");

    host_snap.phase = POMO_PHASE_WORK;
    host_snap.running = true;
    host_snap.total_ms = 25u * 60000u;
    host_snap.remaining_ms = 13u * 60000u;
    host_snap.cycle_done = 2;
    host_snap.today_count = 2;
    frame("focus_running");

    host_snap.phase = POMO_PHASE_SHORT;
    host_snap.running = true;
    host_snap.total_ms = 5u * 60000u;
    host_snap.remaining_ms = 2u * 60000u;
    frame("focus_break");

    s_screen = DEV_SCREEN_WEATHER;
    s_weather_view = 0;
    host_us = 2000100000LL;
    frame("weather_now");
    s_weather_view = 1;
    frame("weather_hours");
    s_weather_view = 2;
    frame("weather_days");

    s_screen = DEV_SCREEN_SETTINGS;
    host_us = 2000200000LL;
    frame("settings");
    g_settings.language = I18N_EN;
    frame("settings_en");
    g_settings.language = I18N_RU;

    s_screen = DEV_SCREEN_CLOCK;
    host_us = 2000300000LL;
    frame("clock_flip");

    s_screen = DEV_SCREEN_MINI;
    s_mini_loaded = true;
    s_mini_count = 0;
    frame("mini_empty");

    puts("frames done");
    return 0;
}
