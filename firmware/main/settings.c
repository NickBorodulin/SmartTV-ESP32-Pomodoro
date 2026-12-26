#include "settings.h"
#include "board.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "settings";

pomo_settings_t g_settings;

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void settings_init(void)
{
    /* Defaults: 25/5/15, long break after 4 focuses, auto-start on, goal 8,
     * backlight 100 % (same as before the PWM brightness feature).
     * Night schedule is opt-in. Weather defaults to Moscow; editable on the
     * web page. */
    memset(&g_settings, 0, sizeof(g_settings));
    g_settings.brightness = 100;
    g_settings.work_min = 25;
    g_settings.short_min = 5;
    g_settings.long_min = 15;
    g_settings.long_every = 4;
    g_settings.auto_start = 1;
    g_settings.daily_goal = 8;
    snprintf(g_settings.face_id, sizeof(g_settings.face_id), "classic");
    g_settings.night_on = 0;
    g_settings.night_start = 23 * 60;
    g_settings.night_end = 7 * 60;
    g_settings.night_brightness = 20;
    g_settings.weather_on = 1;
    g_settings.activity = 0;
    g_settings.language = 1; /* Russian by default */
    g_settings.weather_units = 0;
    g_settings.weather_rain = 0;
    g_settings.hour12 = 0;
    g_settings.focus_hide = 0;
    g_settings.boot_screen = 0; /* Часы */
    for (int i = 0; i < 5; ++i) g_settings.screen_order[i] = (uint8_t)i;
    g_settings.screen_hidden = 0;
    g_settings.mini_order[0] = '\0';
    snprintf(g_settings.weather_city, sizeof(g_settings.weather_city), "%s", "Москва");
    g_settings.weather_lat_e4 = 557558; /* Moscow, 55.7558 N */
    g_settings.weather_lon_e4 = 376173; /* 37.6173 E */

    nvs_handle_t h;
    if (nvs_open(POMO_NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }

    uint8_t v = 0;
    uint16_t v16 = 0;
    int32_t i32 = 0;
    if (nvs_get_u8(h, "bright", &v) == ESP_OK) g_settings.brightness = (uint8_t)clamp_int(v, 5, 100);
    if (nvs_get_u8(h, "pwork", &v) == ESP_OK) g_settings.work_min = (uint8_t)clamp_int(v, 1, 99);
    if (nvs_get_u8(h, "pshort", &v) == ESP_OK) g_settings.short_min = (uint8_t)clamp_int(v, 1, 60);
    if (nvs_get_u8(h, "plong", &v) == ESP_OK) g_settings.long_min = (uint8_t)clamp_int(v, 1, 99);
    if (nvs_get_u8(h, "plonge", &v) == ESP_OK) g_settings.long_every = (uint8_t)clamp_int(v, 0, 12);
    if (nvs_get_u8(h, "pauto", &v) == ESP_OK) g_settings.auto_start = v ? 1 : 0;
    if (nvs_get_u8(h, "pgoal", &v) == ESP_OK) g_settings.daily_goal = (uint8_t)clamp_int(v, 0, 99);
    char fid[24] = "";
    size_t fidlen = sizeof(fid);
    if (nvs_get_str(h, "faceid", fid, &fidlen) == ESP_OK && fid[0] != '\0') {
        snprintf(g_settings.face_id, sizeof(g_settings.face_id), "%s", fid);
    } else if (nvs_get_u8(h, "face", &v) == ESP_OK) {
        /* v0.4.x stored a numeric index; carry the user's choice over. */
        snprintf(g_settings.face_id, sizeof(g_settings.face_id), "%s",
                 v == 1 ? "neon" : (v == 2 ? "flip" : "classic"));
    }
    if (nvs_get_u8(h, "nighton", &v) == ESP_OK) g_settings.night_on = v ? 1 : 0;
    if (nvs_get_u16(h, "nstart", &v16) == ESP_OK) g_settings.night_start = (uint16_t)clamp_int(v16, 0, 1439);
    if (nvs_get_u16(h, "nend", &v16) == ESP_OK) g_settings.night_end = (uint16_t)clamp_int(v16, 0, 1439);
    if (nvs_get_u8(h, "nbright", &v) == ESP_OK) g_settings.night_brightness = (uint8_t)clamp_int(v, 1, 100);
    if (nvs_get_u8(h, "wxon", &v) == ESP_OK) g_settings.weather_on = v ? 1 : 0;
    if (nvs_get_u8(h, "activity", &v) == ESP_OK) g_settings.activity = (uint8_t)clamp_int(v, 0, 4);
    if (nvs_get_u8(h, "lang", &v) == ESP_OK) g_settings.language = (uint8_t)clamp_int(v, 0, 6);
    if (nvs_get_u8(h, "wxunit", &v) == ESP_OK) g_settings.weather_units = v ? 1 : 0;
    if (nvs_get_u8(h, "wxrain", &v) == ESP_OK) g_settings.weather_rain = v ? 1 : 0;
    if (nvs_get_u8(h, "hour12", &v) == ESP_OK) g_settings.hour12 = v ? 1 : 0;
    if (nvs_get_u8(h, "focushide", &v) == ESP_OK) g_settings.focus_hide = v ? 1 : 0;
    if (nvs_get_u8(h, "bootscr", &v) == ESP_OK) g_settings.boot_screen = (uint8_t)clamp_int(v, 0, 4);
    {
        uint8_t ord[5];
        size_t olen = sizeof(ord);
        if (nvs_get_blob(h, "scrorder", ord, &olen) == ESP_OK && olen == sizeof(ord)) {
            bool ok = true;
            uint8_t seen = 0;
            for (int i = 0; i < 5; ++i) {
                if (ord[i] >= 5 || (seen & (1u << ord[i]))) { ok = false; break; }
                seen |= (uint8_t)(1u << ord[i]);
            }
            if (ok) memcpy(g_settings.screen_order, ord, sizeof(ord));
        }
    }
    if (nvs_get_u8(h, "scrhide", &v) == ESP_OK && (v & 0x1f) != 0x1f)
        g_settings.screen_hidden = (uint8_t)(v & 0x1f);
    {
        char mo[sizeof(g_settings.mini_order)];
        size_t molen = sizeof(mo);
        if (nvs_get_str(h, "miniorder", mo, &molen) == ESP_OK)
            snprintf(g_settings.mini_order, sizeof(g_settings.mini_order), "%s", mo);
    }
    char city[40] = "";
    size_t citylen = sizeof(city);
    if (nvs_get_str(h, "wxcity", city, &citylen) == ESP_OK && city[0] != '\0') {
        snprintf(g_settings.weather_city, sizeof(g_settings.weather_city), "%s", city);
    }
    {
        char wfid[sizeof(g_settings.weather_face_id)] = "";
        size_t wfidlen = sizeof(wfid);
        if (nvs_get_str(h, "wfaceid", wfid, &wfidlen) == ESP_OK)
            snprintf(g_settings.weather_face_id, sizeof(g_settings.weather_face_id), "%s", wfid);
    }
    {
        char tid[sizeof(g_settings.theme_id)] = "";
        size_t tidlen = sizeof(tid);
        if (nvs_get_str(h, "themeid", tid, &tidlen) == ESP_OK)
            snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", tid);
    }
    if (nvs_get_i32(h, "wxlat", &i32) == ESP_OK) g_settings.weather_lat_e4 = i32;
    if (nvs_get_i32(h, "wxlon", &i32) == ESP_OK) g_settings.weather_lon_e4 = i32;

    if (g_settings.weather_lat_e4 < -900000 || g_settings.weather_lat_e4 > 900000) {
        g_settings.weather_lat_e4 = 557558;
    }
    if (g_settings.weather_lon_e4 < -1800000 || g_settings.weather_lon_e4 > 1800000) {
        g_settings.weather_lon_e4 = 376173;
    }

    nvs_close(h);
    ESP_LOGI(TAG, "settings: bright=%u, work=%u, short=%u, long=%u, every=%u, auto=%u, goal=%u, face=%s, night=%u",
             g_settings.brightness, g_settings.work_min, g_settings.short_min,
             g_settings.long_min, g_settings.long_every, g_settings.auto_start,
             g_settings.daily_goal, g_settings.face_id, g_settings.night_on);
}

bool settings_save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(POMO_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_u8(h, "bright", g_settings.brightness);
    if (err == ESP_OK) err = nvs_set_u8(h, "pwork", g_settings.work_min);
    if (err == ESP_OK) err = nvs_set_u8(h, "pshort", g_settings.short_min);
    if (err == ESP_OK) err = nvs_set_u8(h, "plong", g_settings.long_min);
    if (err == ESP_OK) err = nvs_set_u8(h, "plonge", g_settings.long_every);
    if (err == ESP_OK) err = nvs_set_u8(h, "pauto", g_settings.auto_start);
    if (err == ESP_OK) err = nvs_set_u8(h, "pgoal", g_settings.daily_goal);
    if (err == ESP_OK) err = nvs_set_str(h, "faceid", g_settings.face_id);
    if (err == ESP_OK) err = nvs_set_u8(h, "nighton", g_settings.night_on);
    if (err == ESP_OK) err = nvs_set_u16(h, "nstart", g_settings.night_start);
    if (err == ESP_OK) err = nvs_set_u16(h, "nend", g_settings.night_end);
    if (err == ESP_OK) err = nvs_set_u8(h, "nbright", g_settings.night_brightness);
    if (err == ESP_OK) err = nvs_set_u8(h, "wxon", g_settings.weather_on);
    if (err == ESP_OK) err = nvs_set_u8(h, "activity", g_settings.activity);
    if (err == ESP_OK) err = nvs_set_u8(h, "lang", g_settings.language);
    if (err == ESP_OK) err = nvs_set_u8(h, "wxunit", g_settings.weather_units);
    if (err == ESP_OK) err = nvs_set_u8(h, "wxrain", g_settings.weather_rain);
    if (err == ESP_OK) err = nvs_set_u8(h, "hour12", g_settings.hour12);
    if (err == ESP_OK) err = nvs_set_u8(h, "focushide", g_settings.focus_hide);
    if (err == ESP_OK) err = nvs_set_u8(h, "bootscr", g_settings.boot_screen);
    if (err == ESP_OK) err = nvs_set_blob(h, "scrorder", g_settings.screen_order, sizeof(g_settings.screen_order));
    if (err == ESP_OK) err = nvs_set_u8(h, "scrhide", g_settings.screen_hidden);
    if (err == ESP_OK) err = nvs_set_str(h, "miniorder", g_settings.mini_order);
    if (err == ESP_OK) err = nvs_set_str(h, "wxcity", g_settings.weather_city);
    if (err == ESP_OK) err = nvs_set_i32(h, "wxlat", g_settings.weather_lat_e4);
    if (err == ESP_OK) err = nvs_set_i32(h, "wxlon", g_settings.weather_lon_e4);
    if (err == ESP_OK) err = nvs_set_str(h, "wfaceid", g_settings.weather_face_id);
    if (err == ESP_OK) err = nvs_set_str(h, "themeid", g_settings.theme_id);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "settings_save: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool settings_is_night(void)
{
    if (!g_settings.night_on) return false;
    time_t now = time(NULL);
    if (now < (time_t)1700000000) return false; /* wall clock not valid yet */

    struct tm tm;
    localtime_r(&now, &tm);
    int minute = tm.tm_hour * 60 + tm.tm_min;
    int start = g_settings.night_start;
    int end = g_settings.night_end;
    if (start == end) return false;
    if (start < end) return minute >= start && minute < end;
    return minute >= start || minute < end;
}

int settings_effective_brightness(void)
{
    return settings_is_night() ? g_settings.night_brightness : g_settings.brightness;
}
