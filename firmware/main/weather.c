#include "weather.h"
#include "i18n.h"
#include "settings.h"
#include "wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSMN_STATIC
#include "jsmn.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "weather";

static weather_info_t s_info;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static volatile bool s_force;
static char s_body[4096];

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

/* Find "key": after `start` and return a pointer to the value. */
static const char *find_value(const char *start, const char *key)
{
    const char *p = strstr(start, key);
    if (!p) return NULL;
    p = strchr(p, ':');
    if (!p) return NULL;
    return skip_ws(p + 1);
}

static bool parse_floats(const char *daily, const char *key, float *out, int n)
{
    const char *p = find_value(daily, key);
    if (!p || *p != '[') return false;
    ++p;
    for (int i = 0; i < n; ++i) {
        p = skip_ws(p);
        char *end = NULL;
        float v = strtof(p, &end);
        if (end == p) return false;
        out[i] = v;
        p = skip_ws(end);
        if (i + 1 < n) {
            if (*p != ',') return false;
            ++p;
        }
    }
    return true;
}

static bool parse_ints(const char *daily, const char *key, int *out, int n)
{
    const char *p = find_value(daily, key);
    if (!p || *p != '[') return false;
    ++p;
    for (int i = 0; i < n; ++i) {
        p = skip_ws(p);
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p) return false;
        out[i] = (int)v;
        p = skip_ws(end);
        if (i + 1 < n) {
            if (*p != ',') return false;
            ++p;
        }
    }
    return true;
}

static bool parse_days(const char *daily, char out[WEATHER_DAYS][11])
{
    const char *p = find_value(daily, "\"time\":");
    if (!p || *p != '[') return false;
    ++p;
    for (int i = 0; i < WEATHER_DAYS; ++i) {
        p = skip_ws(p);
        if (*p != '"') return false;
        ++p;
        int len = 0;
        while (*p && *p != '"') {
            if (len < 10) out[i][len] = *p;
            ++len;
            ++p;
        }
        if (*p != '"' || len != 10) return false;
        out[i][10] = '\0';
        ++p;
        p = skip_ws(p);
        if (i + 1 < WEATHER_DAYS) {
            if (*p != ',') return false;
            ++p;
        }
    }
    return true;
}

static bool parse_hour_times(const char *hourly, char out[WEATHER_HOURS][6])
{
    const char *p = find_value(hourly, "\"time\":");
    if (!p || *p != '[') return false;
    ++p;
    for (int i = 0; i < WEATHER_HOURS; ++i) {
        p = skip_ws(p);
        if (*p != '"') return false;
        ++p;
        const char *ts = p;
        while (*p && *p != '"') ++p;
        if (*p != '"' || p - ts < 16) return false;
        memcpy(out[i], ts + 11, 5); /* YYYY-MM-DDTHH:MM -> HH:MM */
        out[i][5] = '\0';
        ++p;
        p = skip_ws(p);
        if (i + 1 < WEATHER_HOURS) {
            if (*p != ',') return false;
            ++p;
        }
    }
    return true;
}

/* Parse the fixed Open-Meteo response format. Returns false on any missing
 * field so that a malformed reply never replaces the last good reading. */
static bool parse_weather(const char *body, weather_info_t *out)
{
    const char *current = strstr(body, "\"current\":");
    const char *daily = strstr(body, "\"daily\":");
    if (!current || !daily) return false;

    weather_info_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    const char *pt = find_value(current, "\"temperature_2m\":");
    const char *pc = find_value(current, "\"weather_code\":");
    if (!pt || !pc) return false;
    char *end = NULL;
    tmp.temp_c = strtof(pt, &end);
    if (end == pt) return false;
    long code = strtol(pc, &end, 10);
    if (end == pc) return false;
    tmp.code = (int)code;
    const char *ph = find_value(current, "\"relative_humidity_2m\":");
    if (ph) {
        long hum = strtol(ph, &end, 10);
        if (end != ph) tmp.humidity = (int)hum;
    }

    if (!parse_days(daily, tmp.day)) return false;
    if (!parse_floats(daily, "\"temperature_2m_max\":", tmp.tmax, WEATHER_DAYS)) return false;
    if (!parse_floats(daily, "\"temperature_2m_min\":", tmp.tmin, WEATHER_DAYS)) return false;
    if (!parse_ints(daily, "\"weather_code\":", tmp.dcode, WEATHER_DAYS)) return false;

    const char *hourly = strstr(body, "\"hourly\":");
    if (hourly && parse_hour_times(hourly, tmp.hour) &&
        parse_floats(hourly, "\"temperature_2m\":", tmp.htemp, WEATHER_HOURS) &&
        parse_ints(hourly, "\"weather_code\":", tmp.hcode, WEATHER_HOURS)) {
        tmp.hour_count = WEATHER_HOURS;
    }

    tmp.valid = true;
    tmp.updated_ms = uptime_ms();
    *out = tmp;
    return true;
}

static bool http_get_weather(const char *url)
{
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 15000,
        .buffer_size = 2048,
        .buffer_size_tx = 512,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;

    esp_http_client_set_header(client, "Accept", "application/json");
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }
    esp_http_client_fetch_headers(client);
    int total = 0;
    for (;;) {
        if (total >= (int)sizeof(s_body) - 1) break;
        int n = esp_http_client_read(client, s_body + total, sizeof(s_body) - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    s_body[total] = '\0';
    int status = esp_http_client_get_status_code(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status != 200 || total == 0) {
        ESP_LOGW(TAG, "Open-Meteo HTTP status %d, %d bytes", status, total);
        return false;
    }

    weather_info_t parsed;
    if (!parse_weather(s_body, &parsed)) {
        ESP_LOGW(TAG, "could not parse Open-Meteo response (%d bytes)", total);
        return false;
    }

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_info = parsed;
    if (s_lock) xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "weather: %.1f C, code %d, today %.1f/%.1f",
             (double)parsed.temp_c, parsed.code,
             (double)parsed.tmax[0], (double)parsed.tmin[0]);
    return true;
}

static void weather_task(void *arg)
{
    (void)arg;
    uint32_t next_ms = 0;
    for (;;) {
        uint32_t now = uptime_ms();
        bool due = g_settings.weather_on && wifi_is_connected() &&
                   (s_force || (int32_t)(now - next_ms) >= 0);
        if (due) {
            s_force = false;
            char url[420];
            snprintf(url, sizeof(url),
                     "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                     "&current=temperature_2m,relative_humidity_2m,weather_code"
                     "&daily=temperature_2m_max,temperature_2m_min,weather_code"
                     "&forecast_days=%d"
                     "&hourly=temperature_2m,weather_code&forecast_hours=%d"
                     "&timezone=auto",
                     (double)g_settings.weather_lat_e4 / 10000.0,
                     (double)g_settings.weather_lon_e4 / 10000.0,
                     WEATHER_DAYS, WEATHER_HOURS);
            bool ok = http_get_weather(url);
            now = uptime_ms();
            next_ms = now + (ok ? 15u * 60u * 1000u : 2u * 60u * 1000u);
        }

        uint32_t wait_ms = 5000;
        if (g_settings.weather_on && wifi_is_connected()) {
            uint32_t n = uptime_ms();
            int32_t left = (int32_t)(next_ms - n);
            if (!s_force && left > 0 && left < (int32_t)wait_ms) {
                wait_ms = (uint32_t)left;
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
    }
}

void weather_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    memset(&s_info, 0, sizeof(s_info));
    if (xTaskCreate(weather_task, "weather", 8192, NULL, 4, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "failed to create weather task");
        s_task = NULL;
    }
}

void weather_request_refresh(void)
{
    s_force = true;
    if (s_task) xTaskNotifyGive(s_task);
}

bool weather_get(weather_info_t *out)
{
    if (!out) return false;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_info;
    if (s_lock) xSemaphoreGive(s_lock);
    return out->valid;
}

const char *weather_describe(int code)
{
    i18n_id_t id = I18N_WX_WEATHER;
    if (code <= 0) id = I18N_WX_CLEAR;
    else if (code <= 2) id = I18N_WX_PARTLY;
    else if (code == 3) id = I18N_WX_CLOUDY;
    else if (code == 45 || code == 48) id = I18N_WX_FOG;
    else if (code >= 51 && code <= 57) id = I18N_WX_DRIZZLE;
    else if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) id = I18N_WX_RAIN;
    else if ((code >= 71 && code <= 77) || code == 85 || code == 86) id = I18N_WX_SNOW;
    else if (code >= 95) id = I18N_WX_THUNDER;
    return i18n_get(id);
}

static bool rain_code(int code)
{
    return (code >= 51 && code <= 67) || (code >= 80 && code <= 86) || (code >= 95);
}

float weather_display_temp(float celsius)
{
    return g_settings.weather_units ? (celsius * 9.0f / 5.0f + 32.0f) : celsius;
}

const char *weather_unit_symbol(void)
{
    return g_settings.weather_units ? "\xC2\xB0" "F" : "\xC2\xB0" "C";
}

bool weather_rain_expected(void)
{
    weather_info_t w;
    if (!weather_get(&w) || !w.valid) return false;
    if (rain_code(w.code)) return true;
    for (int i = 0; i < WEATHER_DAYS; ++i) {
        if (rain_code(w.dcode[i])) return true;
    }
    return false;
}

/* ---------------- Open-Meteo geocoding (city search) ---------------- */

static int gc_skip(const jsmntok_t *t, int i)
{
    int j = i + 1;
    if (t[i].type == JSMN_OBJECT) {
        for (int k = 0; k < t[i].size; ++k) {
            j = gc_skip(t, j);
            j = gc_skip(t, j);
        }
    } else if (t[i].type == JSMN_ARRAY) {
        for (int k = 0; k < t[i].size; ++k) j = gc_skip(t, j);
    }
    return j;
}

static bool gc_copy(const char *js, const jsmntok_t *t, char *out, size_t cap)
{
    if (!t || t->type != JSMN_STRING || !out || cap == 0) return false;
    size_t o = 0;
    for (int i = t->start; i < t->end; ++i) {
        char c = js[i];
        if (c == '\\' && i + 1 < t->end) {
            char e = js[++i];
            if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else c = e;
        }
        if (o + 1 >= cap) return false;
        out[o++] = c;
    }
    out[o] = '\0';
    return true;
}

static bool gc_eq(const char *js, const jsmntok_t *t, const char *want)
{
    char tmp[32];
    return gc_copy(js, t, tmp, sizeof(tmp)) && strcmp(tmp, want) == 0;
}

static int gc_get(const char *js, const jsmntok_t *t, int obj, const char *key)
{
    if (obj < 0 || t[obj].type != JSMN_OBJECT) return -1;
    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        if (t[i].type == JSMN_STRING && gc_eq(js, &t[i], key)) return i + 1;
        i = gc_skip(t, i + 1);
    }
    return -1;
}

static void json_escape(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; p && *p; ++p) {
        if (*p == '"' || *p == '\\') {
            if (o + 2 >= cap) break;
            dst[o++] = '\\';
            dst[o++] = (char)*p;
        } else if (*p >= 0x20) {
            if (o + 1 >= cap) break;
            dst[o++] = (char)*p;
        }
    }
    if (cap) dst[o] = '\0';
}

static bool http_get_text(const char *url, char *buf, size_t cap)
{
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 15000,
        .buffer_size = 2048,
        .buffer_size_tx = 512,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "geocode open: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }
    esp_http_client_fetch_headers(client);
    int total = 0;
    for (;;) {
        if (total >= (int)cap - 1) break;
        int n = esp_http_client_read(client, buf + total, cap - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    buf[total] = '\0';
    int status = esp_http_client_get_status_code(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (status != 200 || total == 0) {
        ESP_LOGW(TAG, "geocode HTTP status %d, %d bytes", status, total);
        return false;
    }
    return true;
}

bool weather_geocode_json(const char *query, char *out, size_t cap)
{
    if (!query || !*query || !out || cap < 64) return false;
    char enc[160];
    size_t eo = 0;
    for (const unsigned char *p = (const unsigned char *)query; *p && eo + 4 < sizeof(enc); ++p) {
        unsigned char c = *p;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '~') {
            enc[eo++] = (char)c;
        } else {
            enc[eo++] = '%';
            static const char hex[] = "0123456789ABCDEF";
            enc[eo++] = hex[c >> 4];
            enc[eo++] = hex[c & 15];
        }
    }
    enc[eo] = '\0';
    char url[384];
    snprintf(url, sizeof(url),
             "http://geocoding-api.open-meteo.com/v1/search?name=%s&count=5&language=ru&format=json",
             enc);
    static char body[4096];
    if (!http_get_text(url, body, sizeof(body))) return false;

    static jsmntok_t toks[512];
    jsmn_parser parser;
    jsmn_init(&parser);
    int ntok = jsmn_parse(&parser, body, strlen(body), toks, 512);
    if (ntok < 1 || toks[0].type != JSMN_OBJECT) return false;
    int results = gc_get(body, toks, 0, "results");
    int pos = snprintf(out, cap, "{\"ok\":true,\"results\":[");
    if (pos < 0 || (size_t)pos >= cap) return false;
    int count = 0;
    if (results >= 0 && toks[results].type == JSMN_ARRAY) {
        int i = results + 1;
        for (int k = 0; k < toks[results].size && count < 5; ++k) {
            if (toks[i].type == JSMN_OBJECT) {
                int name = gc_get(body, toks, i, "name");
                int lat = gc_get(body, toks, i, "latitude");
                int lon = gc_get(body, toks, i, "longitude");
                if (name >= 0 && lat >= 0 && lon >= 0) {
                    char nm[96] = "", admin[96] = "", country[96] = "";
                    char eb[256], ea[256], ec[256];
                    char la[32], lo[32];
                    gc_copy(body, &toks[name], nm, sizeof(nm));
                    gc_copy(body, &toks[lat], la, sizeof(la));
                    gc_copy(body, &toks[lon], lo, sizeof(lo));
                    int a = gc_get(body, toks, i, "admin1");
                    int c = gc_get(body, toks, i, "country");
                    if (a >= 0) gc_copy(body, &toks[a], admin, sizeof(admin));
                    if (c >= 0) gc_copy(body, &toks[c], country, sizeof(country));
                    json_escape(eb, sizeof(eb), nm);
                    json_escape(ea, sizeof(ea), admin);
                    json_escape(ec, sizeof(ec), country);
                    int w = snprintf(out + pos, cap - pos,
                                     "%s{\"name\":\"%s\",\"admin1\":\"%s\",\"country\":\"%s\",\"lat\":%s,\"lon\":%s}",
                                     count ? "," : "", eb, ea, ec, la, lo);
                    if (w < 0 || (size_t)w >= cap - pos) return false;
                    pos += w;
                    count++;
                }
            }
            i = gc_skip(toks, i);
        }
    }
    int w = snprintf(out + pos, cap - pos, "]}");
    return w > 0 && (size_t)w < cap - pos;
}
