#include "web.h"
#include "board.h"
#include "wifi.h"
#include "storage.h"
#include "app_control.h"
#include "assets_bootstrap.h"
#include "display.h"
#include "appdata.h"
#include "facepack.h"
#include "pomodoro.h"
#include "settings.h"
#include "weather.h"
#include "theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <math.h>

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "web";
static httpd_handle_t s_httpd;
static volatile bool s_ota_busy;

static size_t json_escape(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return 0;
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; p && *p; ++p) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            if (o + 2 >= cap) break;
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c < 0x20) {
            if (o + 6 >= cap) break;
            o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", c);
        } else {
            if (o + 1 >= cap) break;
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
    return o;
}

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *text)
{
    char escaped[180];
    char json[256];
    json_escape(escaped, sizeof(escaped), text);
    snprintf(json, sizeof(json), "{\"ok\":false,\"error\":\"%s\"}", escaped);
    return send_json(req, status, json);
}

/* HTML lives in LittleFS (/storage/index.html). The bootstrap copy in the app
 * is only an emergency fallback if the file is missing. */
static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    FILE *f = fopen(STORAGE_HTML_PATH, "rb");
    if (!f) {
        ESP_LOGW(TAG, "%s missing; serving embedded fallback", STORAGE_HTML_PATH);
        return httpd_resp_send(req, bootstrap_index_html, bootstrap_index_html_len);
    }

    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) {
            fclose(f);
            httpd_resp_send_chunk(req, NULL, 0);
            return ESP_FAIL;
        }
    }
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static const char *phase_name_json(pomo_phase_t phase)
{
    switch (phase) {
    case POMO_PHASE_WORK: return "work";
    case POMO_PHASE_SHORT: return "short";
    case POMO_PHASE_LONG: return "long";
    default: return "idle";
    }
}

static int append_json(char *buf, size_t cap, int pos, const char *fmt, ...)
{
    if (pos < 0 || (size_t)pos >= cap) return -1;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + pos, cap - (size_t)pos, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - (size_t)pos) return -1;
    return pos + n;
}

static bool query_get(httpd_req_t *req, const char *key, char *out, size_t cap)
{
    char query[512];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
        return false;
    }
    return httpd_query_key_value(query, key, out, cap) == ESP_OK;
}

/* Decode %XX and '+' in place (query_get returns the raw query value). */
static void url_decode(char *s)
{
    char *d = s;
    for (char *p = s; *p; ++p) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char hex[3] = {p[1], p[2], 0};
            *d++ = (char)strtol(hex, NULL, 16);
            p += 2;
        } else if (*p == '+') {
            *d++ = ' ';
        } else {
            *d++ = *p;
        }
    }
    *d = '\0';
}

static bool query_get_int(httpd_req_t *req, const char *key, int *out)
{
    char val[24];
    if (!query_get(req, key, val, sizeof(val))) return false;
    char *end = NULL;
    long v = strtol(val, &end, 10);
    if (end == val || (end && *end != '\0')) return false;
    *out = (int)v;
    return true;
}

static bool query_get_float(httpd_req_t *req, const char *key, float *out)
{
    char val[32];
    if (!query_get(req, key, val, sizeof(val))) return false;
    char *end = NULL;
    float v = strtof(val, &end);
    if (end == val || (end && *end != '\0')) return false;
    *out = v;
    return true;
}

static esp_err_t info_get_handler(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    char ip[16] = "";
    char ssid_raw[33] = "";
    char ssid[256];
    char city_esc[200];
    static char json[4096];

    wifi_get_ip(ip, sizeof(ip));
    wifi_get_ssid(ssid_raw, sizeof(ssid_raw));
    json_escape(ssid, sizeof(ssid), ssid_raw);
    json_escape(city_esc, sizeof(city_esc), g_settings.weather_city);

    int pos = snprintf(json, sizeof(json),
                       "{\"ok\":true,\"version\":\"%s\",\"slot\":\"%s\",\"next\":\"%s\","
                       "\"ip\":\"%s\",\"connected\":%s,\"ssid\":\"%s\","
                       "\"mode\":\"%s\",\"has_creds\":%s,\"storage\":%s,"
                       "\"build\":\"%s %s\",\"idf\":\"%s\",\"free_heap\":%u",
                       app ? app->version : POMO_VERSION,
                       run ? run->label : "",
                       next ? next->label : "",
                       ip,
                       wifi_is_connected() ? "true" : "false",
                       ssid,
                       wifi_in_setup_mode() ? "setup" : "clock",
                       wifi_has_credentials() ? "true" : "false",
                       storage_is_ok() ? "true" : "false",
                       app ? app->date : "",
                       app ? app->time : "",
                       app ? app->idf_ver : "",
                       (unsigned)esp_get_free_heap_size());

    pos = append_json(json, sizeof(json), pos,
                      ",\"brightness\":%u,\"work\":%u,\"short\":%u,\"long\":%u,"
                      "\"long_every\":%u,\"auto_start\":%u,\"goal\":%u,"
                      "\"face_id\":\"%s\",\"weather_face_id\":\"%s\",\"night_on\":%u,\"night_start\":%u,\"night_end\":%u,"
                      "\"night_brightness\":%u,\"weather_on\":%u,"
                      "\"activity\":%u,\"language\":%u,\"hour12\":%u,\"focus_hide\":%u,"
                      "\"boot_screen\":%u,"
                      "\"screen_order\":[%u,%u,%u,%u,%u],"
                      "\"screen_hidden\":%u,\"mini_order\":\"%s\","
                      "\"weather_lat\":%.4f,\"weather_lon\":%.4f,"
                      "\"weather_units\":%u,\"weather_rain\":%u,\"weather_city\":\"%s\","
                      "\"brightness_now\":%u,\"full_frame\":%s,\"heap\":%u,\"screen\":%u,"
                      "\"data_ok\":%s,\"data_age_s\":%u",
                      (unsigned)g_settings.brightness,
                      (unsigned)g_settings.work_min,
                      (unsigned)g_settings.short_min,
                      (unsigned)g_settings.long_min,
                      (unsigned)g_settings.long_every,
                      (unsigned)g_settings.auto_start,
                      (unsigned)g_settings.daily_goal,
                      g_settings.face_id,
                      g_settings.weather_face_id,
                      (unsigned)g_settings.night_on,
                      (unsigned)g_settings.night_start,
                      (unsigned)g_settings.night_end,
                      (unsigned)g_settings.night_brightness,
                      (unsigned)g_settings.weather_on,
                      (unsigned)g_settings.activity,
                      (unsigned)g_settings.language,
                      (unsigned)g_settings.hour12,
                      (unsigned)g_settings.focus_hide,
                      (unsigned)g_settings.boot_screen,
                      (unsigned)g_settings.screen_order[0],
                      (unsigned)g_settings.screen_order[1],
                      (unsigned)g_settings.screen_order[2],
                      (unsigned)g_settings.screen_order[3],
                      (unsigned)g_settings.screen_order[4],
                      (unsigned)g_settings.screen_hidden,
                      g_settings.mini_order,
                      (double)g_settings.weather_lat_e4 / 10000.0,
                      (double)g_settings.weather_lon_e4 / 10000.0,
                      (unsigned)g_settings.weather_units,
                      (unsigned)g_settings.weather_rain,
                      city_esc,
                      (unsigned)settings_effective_brightness(),
                      display_full_frame() ? "true" : "false",
                      (unsigned)esp_get_free_heap_size(),
                      (unsigned)app_current_screen(),
                      facepack_data_last_ok() ? "true" : "false",
                      (unsigned)facepack_data_last_age_s());

    pomo_snapshot_t snap;
    pomodoro_snapshot(&snap);
    pos = append_json(json, sizeof(json), pos,
                      ",\"pomo\":{\"phase\":\"%s\",\"running\":%s,"
                      "\"remaining_ms\":%u,\"total_ms\":%u,\"cycle_done\":%u,"
                      "\"today_count\":%u,\"total_sessions\":%u,\"total_minutes\":%u}",
                      phase_name_json(snap.phase),
                      snap.running ? "true" : "false",
                      (unsigned)snap.remaining_ms,
                      (unsigned)snap.total_ms,
                      (unsigned)snap.cycle_done,
                      (unsigned)snap.today_count,
                      (unsigned)snap.total_sessions,
                      (unsigned)snap.total_minutes);

    pos = append_json(json, sizeof(json), pos, ",\"saved_networks\":[");
    int saved_n = wifi_get_saved_count();
    for (int i = 0; i < saved_n; ++i) {
        char net[33];
        if (!wifi_get_saved_ssid(i, net, sizeof(net))) break;
        char esc[160];
        json_escape(esc, sizeof(esc), net);
        pos = append_json(json, sizeof(json), pos, "%s\"%s\"", i ? "," : "", esc);
    }
    pos = append_json(json, sizeof(json), pos, "]");

    weather_info_t wx;
    if (weather_get(&wx)) {
        pos = append_json(json, sizeof(json), pos,
                          ",\"weather\":{\"valid\":true,\"rain\":%s,\"hum\":%d,\"code\":%d,\"desc\":\"%s\","
                          "\"temp\":%.1f,\"days\":[",
                          weather_rain_expected() ? "true" : "false",
                          wx.humidity, wx.code, weather_describe(wx.code), (double)wx.temp_c);
        for (int i = 0; i < WEATHER_DAYS; ++i) {
            pos = append_json(json, sizeof(json), pos,
                              "%s{\"d\":\"%s\",\"max\":%.1f,\"min\":%.1f,"
                              "\"code\":%d,\"desc\":\"%s\"}",
                              i ? "," : "", wx.day[i],
                              (double)wx.tmax[i], (double)wx.tmin[i],
                              wx.dcode[i], weather_describe(wx.dcode[i]));
        }
        pos = append_json(json, sizeof(json), pos, "]}");
    } else {
        pos = append_json(json, sizeof(json), pos, ",\"weather\":{\"valid\":false}");
    }

    pos = append_json(json, sizeof(json), pos, ",\"week\":[");
    pomo_day_t week[7];
    pomodoro_week(week);
    for (int i = 0; i < 7; ++i) {
        char label[8] = "--";
        if (week[i].date != 0) {
            snprintf(label, sizeof(label), "%02u.%02u",
                     (unsigned)((week[i].date / 100) % 100),
                     (unsigned)(week[i].date % 100));
        }
        pos = append_json(json, sizeof(json), pos, "%s{\"d\":\"%s\",\"n\":%u}",
                          i ? "," : "", label, (unsigned)week[i].count);
    }
    pos = append_json(json, sizeof(json), pos, "]}");
    if (pos < 0) {
        return send_error(req, "500 Internal Server Error", "info json overflow");
    }

    return send_json(req, "200 OK", json);
}

static esp_err_t ota_post_handler(httpd_req_t *req)
{
    if (s_ota_busy) {
        return send_error(req, "409 Conflict", "OTA already in progress");
    }
    s_ota_busy = true;

    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    const size_t total = req->content_len;
    if (!part) {
        s_ota_busy = false;
        return send_error(req, "500 Internal Server Error", "no OTA partition");
    }
    if (total == 0) {
        s_ota_busy = false;
        return send_error(req, "411 Length Required", "Content-Length required");
    }
    if (total > part->size) {
        s_ota_busy = false;
        ESP_LOGW(TAG, "OTA image too big: %u > %u", (unsigned)total, (unsigned)part->size);
        return send_error(req, "413 Payload Too Large", "image larger than OTA slot");
    }

    ESP_LOGI(TAG, "OTA start: %u bytes -> %s (0x%08x)",
             (unsigned)total, part->label, (unsigned)part->address);

    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(part, total, &handle);
    if (err != ESP_OK) {
        s_ota_busy = false;
        ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
        return send_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    uint8_t buf[1024];
    size_t done = 0;
    int timeouts = 0;
    while (done < total) {
        size_t want = total - done;
        if (want > sizeof(buf)) want = sizeof(buf);
        int n = httpd_req_recv(req, (char *)buf, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts >= 5) {
                err = ESP_ERR_TIMEOUT;
                break;
            }
            continue;
        }
        if (n <= 0) {
            err = ESP_FAIL;
            break;
        }
        timeouts = 0;
        err = esp_ota_write(handle, buf, (size_t)n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write: %s", esp_err_to_name(err));
            break;
        }
        done += (size_t)n;
    }

    if (err == ESP_OK && done == total) {
        err = esp_ota_end(handle);
        handle = 0;
        if (err == ESP_OK) {
            err = esp_ota_set_boot_partition(part);
        }
    } else {
        if (handle) esp_ota_abort(handle);
    }

    if (err != ESP_OK) {
        s_ota_busy = false;
        ESP_LOGE(TAG, "OTA failed after %u/%u bytes: %s", (unsigned)done, (unsigned)total,
                 esp_err_to_name(err));
        return send_error(req, "400 Bad Request", esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "OTA OK: %u bytes written, boot partition = %s. Rebooting...",
             (unsigned)done, part->label);
    s_ota_busy = false;
    send_json(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
    return ESP_OK;
}

static bool url_decode(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return false;
    size_t o = 0;
    for (const char *p = src; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            int hi = isxdigit((unsigned char)p[1]) ? tolower((unsigned char)p[1]) : -1;
            int lo = isxdigit((unsigned char)p[2]) ? tolower((unsigned char)p[2]) : -1;
            if (hi < 0 || lo < 0) return false;
            hi = (hi >= 'a') ? hi - 'a' + 10 : hi - '0';
            lo = (lo >= 'a') ? lo - 'a' + 10 : lo - '0';
            c = (unsigned char)((hi << 4) | lo);
            p += 2;
        }
        if (o + 1 >= cap) return false;
        dst[o++] = (char)c;
    }
    dst[o] = '\0';
    return true;
}

static esp_err_t wifi_post_handler(httpd_req_t *req)
{
    char body[512];
    const size_t len = req->content_len;
    if (len == 0 || len >= sizeof(body)) {
        return send_error(req, "400 Bad Request", "invalid request length");
    }
    size_t got = 0;
    while (got < len) {
        int n = httpd_req_recv(req, body + got, len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return send_error(req, "400 Bad Request", "request read failed");
        got += (size_t)n;
    }
    body[got] = '\0';

    char ssid[33] = "";
    char pass[65] = "";
    bool has_ssid = false;
    char *p = body;
    while (p && *p) {
        char *amp = strchr(p, '&');
        if (amp) *amp++ = '\0';
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = '\0';
            char val[96];
            if (url_decode(val, sizeof(val), eq + 1)) {
                if (strcmp(p, "ssid") == 0) {
                    if (strlen(val) > 32) {
                        return send_error(req, "400 Bad Request", "SSID too long");
                    }
                    strcpy(ssid, val);
                    has_ssid = val[0] != '\0';
                } else if (strcmp(p, "password") == 0) {
                    if (strlen(val) > 64) {
                        return send_error(req, "400 Bad Request", "password too long");
                    }
                    strcpy(pass, val);
                }
            }
        }
        p = amp;
    }

    if (!has_ssid) {
        return send_error(req, "400 Bad Request", "SSID is required");
    }
    if (!wifi_save_credentials(ssid, pass)) {
        return send_error(req, "500 Internal Server Error", "could not save credentials");
    }

    ESP_LOGI(TAG, "Wi-Fi credentials saved (SSID '%s'), rebooting", ssid);
    send_json(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

/* Enter Wi-Fi setup mode: set a one-shot RTC flag and reboot. The next boot
 * starts the AP with the unassociated STA interface enabled for scanning
 * (Pomodoro-Setup) and shows the QR setup screen. */
static esp_err_t setup_post_handler(httpd_req_t *req)
{
    if (wifi_in_setup_mode()) {
        return send_error(req, "409 Conflict", "already in setup mode");
    }
    ESP_LOGI(TAG, "setup mode requested from web");
    send_json(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(600));
    app_request_setup();
    return ESP_OK;
}

/* Leave setup mode without changing credentials (only if a network is saved). */
static esp_err_t exit_setup_post_handler(httpd_req_t *req)
{
    if (!wifi_in_setup_mode()) {
        return send_error(req, "409 Conflict", "not in setup mode");
    }
    if (!wifi_has_credentials()) {
        return send_error(req, "400 Bad Request", "no saved Wi-Fi credentials");
    }
    ESP_LOGI(TAG, "leaving setup mode from web");
    send_json(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(600));
    esp_restart();
    return ESP_OK;
}

static esp_err_t scan_get_handler(httpd_req_t *req)
{
    if (!wifi_in_setup_mode()) {
        return send_error(req, "409 Conflict", "scan is available only in setup mode");
    }

    static wifi_scan_item_t nets[20];
    int n = wifi_scan_networks(nets, 20);
    if (n < 0) {
        return send_error(req, "500 Internal Server Error", "Wi-Fi scan failed");
    }

    static char json[4096];
    int pos = snprintf(json, sizeof(json), "{\"ok\":true,\"networks\":[");
    for (int i = 0; i < n; ++i) {
        char ssid[256];
        json_escape(ssid, sizeof(ssid), nets[i].ssid);
        pos = append_json(json, sizeof(json), pos,
                          "%s{\"ssid\":\"%s\",\"rssi\":%d,\"channel\":%u,\"secure\":%s}",
                          i ? "," : "", ssid, (int)nets[i].rssi,
                          (unsigned)nets[i].channel,
                          nets[i].secure ? "true" : "false");
    }
    pos = append_json(json, sizeof(json), pos, "]}");
    if (pos < 0) {
        return send_error(req, "500 Internal Server Error", "scan json overflow");
    }
    return send_json(req, "200 OK", json);
}

static esp_err_t pomo_post_handler(httpd_req_t *req)
{
    char cmd[16];
    if (!query_get(req, "cmd", cmd, sizeof(cmd))) {
        return send_error(req, "400 Bad Request", "cmd is required");
    }
    pomo_cmd_t c;
    if (strcmp(cmd, "toggle") == 0) c = POMO_CMD_TOGGLE;
    else if (strcmp(cmd, "start") == 0) c = POMO_CMD_START;
    else if (strcmp(cmd, "pause") == 0) c = POMO_CMD_PAUSE;
    else if (strcmp(cmd, "skip") == 0) c = POMO_CMD_SKIP;
    else if (strcmp(cmd, "reset") == 0) c = POMO_CMD_RESET;
    else if (strcmp(cmd, "focus") == 0) c = POMO_CMD_FOCUS;
    else if (strcmp(cmd, "short") == 0) c = POMO_CMD_SHORT;
    else if (strcmp(cmd, "long") == 0) c = POMO_CMD_LONG;
    else return send_error(req, "400 Bad Request", "unknown pomodoro command");

    pomodoro_command(c);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t pomo_config_post_handler(httpd_req_t *req)
{
    int work, short_min, long_min, long_every, auto_start, goal;
    int activity = -1;
    bool has_activity = query_get_int(req, "activity", &activity);
    if (!query_get_int(req, "work", &work) ||
        !query_get_int(req, "short", &short_min) ||
        !query_get_int(req, "long", &long_min) ||
        !query_get_int(req, "long_every", &long_every) ||
        !query_get_int(req, "auto_start", &auto_start) ||
        !query_get_int(req, "goal", &goal)) {
        return send_error(req, "400 Bad Request", "missing or invalid pomodoro setting");
    }
    if (work < 1 || work > 99 || short_min < 1 || short_min > 60 ||
        long_min < 1 || long_min > 99 || long_every < 0 || long_every > 12 ||
        (auto_start != 0 && auto_start != 1) || goal < 0 || goal > 99 ||
        (has_activity && (activity < 0 || activity > 4))) {
        return send_error(req, "400 Bad Request", "pomodoro setting out of range");
    }

    g_settings.work_min = (uint8_t)work;
    g_settings.short_min = (uint8_t)short_min;
    g_settings.long_min = (uint8_t)long_min;
    g_settings.long_every = (uint8_t)long_every;
    g_settings.auto_start = (uint8_t)auto_start;
    g_settings.daily_goal = (uint8_t)goal;
    if (has_activity) g_settings.activity = (uint8_t)activity;
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save settings");
    }
    ESP_LOGI(TAG, "pomodoro settings: %d/%d/%d every=%d auto=%d goal=%d",
             work, short_min, long_min, long_every, auto_start, goal);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t brightness_post_handler(httpd_req_t *req)
{
    int value;
    if (!query_get_int(req, "value", &value) || value < 5 || value > 100) {
        return send_error(req, "400 Bad Request", "brightness must be 5..100");
    }
    g_settings.brightness = (uint8_t)value;
    display_set_backlight(settings_effective_brightness());
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save brightness");
    }
    ESP_LOGI(TAG, "brightness: %d%%", value);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t screen_post_handler(httpd_req_t *req)
{
    int value = -1;
    if (!query_get_int(req, "value", &value)) {
        return send_error(req, "400 Bad Request", "screen value is required");
    }
    if (value < 0 || value >= 5) {
        return send_error(req, "400 Bad Request", "screen value must be 0..4");
    }
    if (g_settings.screen_hidden & (1u << value)) {
        return send_error(req, "400 Bad Request", "screen is hidden in the carousel");
    }
    app_request_screen((uint8_t)value);
    ESP_LOGI(TAG, "web screen switch requested: %d", value);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t face_post_handler(httpd_req_t *req)
{
    char value[FACEPACK_MAX_ID];
    if (!query_get(req, "value", value, sizeof(value)) || value[0] == '\0') {
        return send_error(req, "400 Bad Request", "face id is required");
    }
    if (!facepack_is_builtin(value)) {
        if (!facepack_valid_id(value)) {
            return send_error(req, "400 Bad Request", "invalid face id");
        }
        facepack_entry_t list[20];
        int n = facepack_list(list, 20);
        bool found = false;
        uint8_t kind = FACEPACK_KIND_CLOCK;
        for (int i = 0; i < n; ++i) {
            if (strcmp(list[i].id, value) == 0) {
                found = true;
                kind = list[i].kind;
                break;
            }
        }
        if (!found) {
            return send_error(req, "404 Not Found", "face is not installed");
        }
        if (kind != FACEPACK_KIND_CLOCK) {
            return send_error(req, "400 Bad Request", "package is not a clock face");
        }
    }
    snprintf(g_settings.face_id, sizeof(g_settings.face_id), "%s", value);
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save face");
    }
    facepack_reload();
    ESP_LOGI(TAG, "clock face: %s", value);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t faces_get_handler(httpd_req_t *req)
{
    static char json[8192];
    int pos = snprintf(json, sizeof(json),
                       "{\"ok\":true,\"active\":\"%s\",\"faces\":[",
                       g_settings.face_id);
    pos = append_json(json, sizeof(json), pos,
                      "{\"id\":\"classic\",\"name\":\"Classic\",\"kind\":\"clock\",\"miniapp\":false,\"builtin\":true},"
                      "{\"id\":\"neon\",\"name\":\"Neon\",\"kind\":\"clock\",\"miniapp\":false,\"builtin\":true},"
                      "{\"id\":\"flip\",\"name\":\"Flip\",\"kind\":\"clock\",\"miniapp\":false,\"builtin\":true}");
    facepack_entry_t list[20];
    int n = facepack_list(list, 20);
    for (int i = 0; i < n; ++i) {
        char id[80], name[160];
        json_escape(id, sizeof(id), list[i].id);
        json_escape(name, sizeof(name), list[i].name);
        pos = append_json(json, sizeof(json), pos,
                          ",{\"id\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"miniapp\":%s,\"builtin\":false}",
                          id, name, facepack_kind_name(list[i].kind),
                          list[i].miniapp ? "true" : "false");
    }
    pos = append_json(json, sizeof(json), pos, "]}");
    if (pos < 0) return send_error(req, "500 Internal Server Error", "faces json overflow");
    return send_json(req, "200 OK", json);
}

/* Read the whole request body. The caller frees the returned buffer. */
static char *read_body(httpd_req_t *req, size_t max_len, size_t *out_len)
{
    size_t len = req->content_len;
    if (len == 0 || len > max_len) return NULL;
    char *buf = (char *)malloc(len + 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < len) {
        int n = httpd_req_recv(req, buf + got, len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { free(buf); return NULL; }
        got += (size_t)n;
    }
    buf[got] = '\0';
    *out_len = got;
    return buf;
}

static esp_err_t face_install_post_handler(httpd_req_t *req)
{
    size_t len = 0;
    char *body = read_body(req, FACEPACK_MAX_JSON - 1, &len);
    if (!body) {
        return send_error(req, "400 Bad Request", "JSON body is empty or too large");
    }
    char id[FACEPACK_MAX_ID], name[40], err[128];
    bool miniapp = false;
    uint8_t kind = FACEPACK_KIND_CLOCK;
    bool ok = facepack_install_json(body, len, id, sizeof(id), name, sizeof(name),
                                    &miniapp, &kind, err, sizeof(err));
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request", err);
    }
    bool save = false;
    if (kind != FACEPACK_KIND_CLOCK && strcmp(g_settings.face_id, id) == 0) {
        snprintf(g_settings.face_id, sizeof(g_settings.face_id), "%s", "classic");
        save = true;
    }
    if (kind != FACEPACK_KIND_WEATHER && strcmp(g_settings.weather_face_id, id) == 0) {
        g_settings.weather_face_id[0] = '\0';
        save = true;
    }
    if (save) settings_save();
    facepack_reload();
    char esc[160];
    json_escape(esc, sizeof(esc), name);
    char reply[320];
    snprintf(reply, sizeof(reply),
             "{\"ok\":true,\"id\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"miniapp\":%s}",
             id, esc, facepack_kind_name(kind), miniapp ? "true" : "false");
    return send_json(req, "200 OK", reply);
}

static esp_err_t face_delete_post_handler(httpd_req_t *req)
{
    char id[FACEPACK_MAX_ID];
    if (!query_get(req, "id", id, sizeof(id)) || id[0] == '\0') {
        return send_error(req, "400 Bad Request", "id is required");
    }
    if (!facepack_valid_id(id) || facepack_is_builtin(id)) {
        return send_error(req, "400 Bad Request", "invalid or built-in face id");
    }
    if (!facepack_delete(id)) {
        return send_error(req, "404 Not Found", "face is not installed");
    }
    if (strcmp(g_settings.face_id, id) == 0) {
        snprintf(g_settings.face_id, sizeof(g_settings.face_id), "classic");
        settings_save();
    }
    if (strcmp(g_settings.weather_face_id, id) == 0) {
        g_settings.weather_face_id[0] = '\0';
        settings_save();
    }
    facepack_reload();
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t themes_get_handler(httpd_req_t *req)
{
    static char json[4096];
    theme_entry_t list[8];
    int n = theme_list(list, 8);
    char active_esc[160];
    json_escape(active_esc, sizeof(active_esc), theme_active_id());
    int pos = snprintf(json, sizeof(json),
                       "{\"ok\":true,\"active\":\"%s\",\"themes\":[", active_esc);
    if (pos < 0 || (size_t)pos >= sizeof(json)) return send_error(req, "500 Internal Server Error", "theme list too large");
    for (int i = 0; i < n; ++i) {
        char name_esc[200];
        json_escape(name_esc, sizeof(name_esc), list[i].name);
        pos = append_json(json, sizeof(json), pos,
                          "%s{\"id\":\"%s\",\"name\":\"%s\",\"active\":%s,\"bytes\":%u}",
                          i ? "," : "", list[i].id, name_esc,
                          list[i].active ? "true" : "false",
                          (unsigned)list[i].bytes);
        if (pos < 0) return send_error(req, "500 Internal Server Error", "theme list too large");
    }
    pos = append_json(json, sizeof(json), pos, "]}");
    if (pos < 0) return send_error(req, "500 Internal Server Error", "theme list too large");
    return send_json(req, "200 OK", json);
}

static esp_err_t theme_install_post_handler(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > THEME_MAX_ZIP) {
        return send_error(req, "400 Bad Request", "theme ZIP is empty or too large");
    }
    theme_ensure_dir();
    FILE *f = fopen(THEME_UPLOAD_PATH, "wb");
    if (!f) return send_error(req, "500 Internal Server Error", "cannot create theme upload file");
    uint8_t buf[512];
    size_t left = req->content_len;
    bool written = true;
    while (left > 0) {
        const size_t want = left < sizeof(buf) ? left : sizeof(buf);
        int n = httpd_req_recv(req, (char *)buf, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0 || fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
            written = false;
            break;
        }
        left -= (size_t)n;
    }
    if (fclose(f) != 0) written = false;
    if (!written || left != 0) {
        remove(THEME_UPLOAD_PATH);
        return send_error(req, "400 Bad Request", "theme upload was interrupted");
    }
    char id[THEME_ID_MAX], name[THEME_NAME_MAX], err[160];
    bool ok = theme_install_zip(THEME_UPLOAD_PATH, id, sizeof(id),
                                name, sizeof(name), err, sizeof(err));
    remove(THEME_UPLOAD_PATH);
    if (!ok) return send_error(req, "400 Bad Request", err[0] ? err : "theme install failed");
    char name_esc[200], reply[320];
    json_escape(name_esc, sizeof(name_esc), name);
    snprintf(reply, sizeof(reply), "{\"ok\":true,\"id\":\"%s\",\"name\":\"%s\"}",
             id, name_esc);
    return send_json(req, "200 OK", reply);
}

static esp_err_t theme_apply_post_handler(httpd_req_t *req)
{
    char id[THEME_ID_MAX];
    if (!query_get(req, "id", id, sizeof(id))) {
        return send_error(req, "400 Bad Request", "theme id is required");
    }
    char err[160];
    if (!theme_apply(id, err, sizeof(err))) {
        return send_error(req, "400 Bad Request", err[0] ? err : "theme failed to load");
    }
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t theme_delete_post_handler(httpd_req_t *req)
{
    char id[THEME_ID_MAX];
    if (!query_get(req, "id", id, sizeof(id)) || id[0] == '\0') {
        return send_error(req, "400 Bad Request", "id is required");
    }
    char err[160];
    if (!theme_delete(id, err, sizeof(err))) {
        return send_error(req, "400 Bad Request", err[0] ? err : "theme delete failed");
    }
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t weather_face_post_handler(httpd_req_t *req)
{
    char value[FACEPACK_MAX_ID];
    if (!query_get(req, "value", value, sizeof(value))) {
        return send_error(req, "400 Bad Request", "weather face id is required");
    }
    if (strcmp(value, "builtin") == 0) value[0] = '\0';
    if (value[0]) {
        if (!facepack_valid_id(value)) {
            return send_error(req, "400 Bad Request", "invalid weather face id");
        }
        facepack_entry_t list[20];
        int n = facepack_list(list, 20);
        bool found = false;
        uint8_t kind = FACEPACK_KIND_CLOCK;
        for (int i = 0; i < n; ++i) {
            if (strcmp(list[i].id, value) == 0) {
                found = true;
                kind = list[i].kind;
                break;
            }
        }
        if (!found) return send_error(req, "404 Not Found", "weather face is not installed");
        if (kind != FACEPACK_KIND_WEATHER) {
            return send_error(req, "400 Bad Request", "package is not a weather face");
        }
    }
    snprintf(g_settings.weather_face_id, sizeof(g_settings.weather_face_id), "%s", value);
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save weather face");
    }
    facepack_reload();
    ESP_LOGI(TAG, "weather face: %s", value[0] ? value : "builtin");
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t apps_data_post_handler(httpd_req_t *req)
{
    size_t len = 0;
    char *body = read_body(req, 768, &len);
    if (!body) {
        return send_error(req, "400 Bad Request", "JSON body is empty or too large");
    }
    char err[96];
    bool ok = appdata_accept_json(body, len, err, sizeof(err));
    free(body);
    if (!ok) return send_error(req, "400 Bad Request", err);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t apps_data_get_handler(httpd_req_t *req)
{
    static char json[2048];
    if (appdata_to_json(json, sizeof(json)) < 0) {
        return send_error(req, "500 Internal Server Error", "appdata json overflow");
    }
    return send_json(req, "200 OK", json);
}

static esp_err_t night_post_handler(httpd_req_t *req)
{
    int enabled, start, end, brightness;
    if (!query_get_int(req, "enabled", &enabled) ||
        !query_get_int(req, "start", &start) ||
        !query_get_int(req, "end", &end) ||
        !query_get_int(req, "brightness", &brightness)) {
        return send_error(req, "400 Bad Request", "missing night setting");
    }
    if ((enabled != 0 && enabled != 1) || start < 0 || start > 1439 ||
        end < 0 || end > 1439 || brightness < 1 || brightness > 100 ||
        (enabled && start == end)) {
        return send_error(req, "400 Bad Request", "night setting out of range");
    }
    g_settings.night_on = (uint8_t)enabled;
    g_settings.night_start = (uint16_t)start;
    g_settings.night_end = (uint16_t)end;
    g_settings.night_brightness = (uint8_t)brightness;
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save night mode");
    }
    display_set_backlight(settings_effective_brightness());
    ESP_LOGI(TAG, "night mode: %d, %02d:%02d..%02d:%02d, brightness %d%%",
             enabled, start / 60, start % 60, end / 60, end % 60, brightness);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t clock_prefs_post_handler(httpd_req_t *req)
{
    int v;
    bool changed = false;
    if (query_get_int(req, "hour12", &v)) {
        if (v != 0 && v != 1) return send_error(req, "400 Bad Request", "hour12 must be 0/1");
        g_settings.hour12 = (uint8_t)v;
        changed = true;
    }
    if (query_get_int(req, "focus_hide", &v)) {
        if (v != 0 && v != 1) return send_error(req, "400 Bad Request", "focus_hide must be 0/1");
        g_settings.focus_hide = (uint8_t)v;
        changed = true;
    }
    if (query_get_int(req, "boot_screen", &v)) {
        if (v < 0 || v > 4) return send_error(req, "400 Bad Request", "boot_screen must be 0..4");
        g_settings.boot_screen = (uint8_t)v;
        changed = true;
    }
    if (!changed) return send_error(req, "400 Bad Request", "no clock preference supplied");
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save clock preferences");
    }
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t screen_order_post_handler(httpd_req_t *req)
{
    int hidden;
    if (!query_get_int(req, "hidden", &hidden) || hidden < 0 || hidden > 31)
        return send_error(req, "400 Bad Request", "hidden must be 0..31");
    if ((hidden & 0x1f) == 0x1f)
        return send_error(req, "400 Bad Request", "at least one screen must stay visible");

    uint8_t order[5];
    uint8_t seen = 0;
    for (int i = 0; i < 5; ++i) {
        char key[] = "s0";
        key[1] = (char)('0' + i);
        int v;
        if (!query_get_int(req, key, &v) || v < 0 || v > 4)
            return send_error(req, "400 Bad Request", "screen order must be a permutation of 0..4");
        if (seen & (1u << v))
            return send_error(req, "400 Bad Request", "screen order contains duplicates");
        seen |= (uint8_t)(1u << v);
        order[i] = (uint8_t)v;
    }
    memcpy(g_settings.screen_order, order, sizeof(order));
    g_settings.screen_hidden = (uint8_t)(hidden & 0x1f);
    if (!settings_save())
        return send_error(req, "500 Internal Server Error", "could not save screen order");
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t mini_order_post_handler(httpd_req_t *req)
{
    char order[sizeof(g_settings.mini_order)];
    if (!query_get(req, "order", order, sizeof(order)))
        return send_error(req, "400 Bad Request", "order is required");
    url_decode(order);
    for (const char *p = order; *p; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == ','))
            return send_error(req, "400 Bad Request", "invalid miniapp id");
    }
    snprintf(g_settings.mini_order, sizeof(g_settings.mini_order), "%s", order);
    if (!settings_save())
        return send_error(req, "500 Internal Server Error", "could not save miniapp order");
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t language_post_handler(httpd_req_t *req)
{
    int value;
    if (!query_get_int(req, "value", &value) || value < 0 || value > 6) {
        return send_error(req, "400 Bad Request", "language must be 0..6");
    }
    g_settings.language = (uint8_t)value;
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save language");
    }
    ESP_LOGI(TAG, "language: %d", value);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t weather_config_post_handler(httpd_req_t *req)
{
    int v;
    bool changed = false;
    bool location_changed = false;
    if (query_get_int(req, "on", &v)) {
        if (v != 0 && v != 1) return send_error(req, "400 Bad Request", "on must be 0/1");
        g_settings.weather_on = (uint8_t)v;
        changed = true;
    }
    if (query_get_int(req, "units", &v)) {
        if (v != 0 && v != 1) return send_error(req, "400 Bad Request", "units must be 0/1");
        g_settings.weather_units = (uint8_t)v;
        changed = true;
    }
    if (query_get_int(req, "rain", &v)) {
        if (v != 0 && v != 1) return send_error(req, "400 Bad Request", "rain must be 0/1");
        g_settings.weather_rain = (uint8_t)v;
        changed = true;
    }
    float lat, lon;
    bool has_lat = query_get_float(req, "lat", &lat);
    bool has_lon = query_get_float(req, "lon", &lon);
    if (has_lat || has_lon) {
        if (!has_lat || !has_lon || !isfinite(lat) || !isfinite(lon) ||
            lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f) {
            return send_error(req, "400 Bad Request", "weather coordinates out of range");
        }
        g_settings.weather_lat_e4 = (int32_t)lroundf(lat * 10000.0f);
        g_settings.weather_lon_e4 = (int32_t)lroundf(lon * 10000.0f);
        char place[128];
        if (query_get(req, "name", place, sizeof(place))) {
            url_decode(place);
            snprintf(g_settings.weather_city, sizeof(g_settings.weather_city), "%.39s", place);
        }
        changed = true;
        location_changed = true;
    }
    if (!changed) {
        return send_error(req, "400 Bad Request", "no weather setting supplied");
    }
    if (!settings_save()) {
        return send_error(req, "500 Internal Server Error", "could not save weather settings");
    }
    if (location_changed && g_settings.weather_on) weather_request_refresh();
    ESP_LOGI(TAG, "weather: on=%u units=%u rain=%u %.4f, %.4f",
             (unsigned)g_settings.weather_on, (unsigned)g_settings.weather_units,
             (unsigned)g_settings.weather_rain,
             (double)g_settings.weather_lat_e4 / 10000.0,
             (double)g_settings.weather_lon_e4 / 10000.0);
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t weather_geocode_get_handler(httpd_req_t *req)
{
    char q[96];
    if (!query_get(req, "q", q, sizeof(q)) || q[0] == '\0') {
        return send_error(req, "400 Bad Request", "q is required");
    }
    url_decode(q);
    static char json[4096];
    if (!weather_geocode_json(q, json, sizeof(json))) {
        return send_error(req, "502 Bad Gateway", "city search failed (open-meteo geocoding)");
    }
    return send_json(req, "200 OK", json);
}

static esp_err_t weather_refresh_post_handler(httpd_req_t *req)
{
    weather_request_refresh();
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t wifi_forget_post_handler(httpd_req_t *req)
{
    int idx;
    if (!query_get_int(req, "index", &idx) || idx < 0) {
        return send_error(req, "400 Bad Request", "index is required");
    }
    if (!wifi_forget_network(idx)) {
        return send_error(req, "400 Bad Request", "saved network not found");
    }
    ESP_LOGI(TAG, "forgot saved network #%d; rebooting", idx);
    send_json(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

/* Catch-all GET handler registered last. In SETUP mode it implements the
 * redirect part of the captive portal: unknown paths (including the OS
 * connectivity probes) go to the setup page on the AP address. */
static esp_err_t captive_get_handler(httpd_req_t *req)
{
    if (strcmp(req->uri, "/favicon.ico") == 0) {
        httpd_resp_set_status(req, "204 No Content");
        return httpd_resp_send(req, NULL, 0);
    }
    if (wifi_in_setup_mode()) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, NULL, 0);
    }
    return send_error(req, "404 Not Found", "not found");
}

static esp_err_t register_uri(const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *))
{
    httpd_uri_t u;
    memset(&u, 0, sizeof(u));
    u.uri = uri;
    u.method = method;
    u.handler = handler;
    u.user_ctx = NULL;
    return httpd_register_uri_handler(s_httpd, &u);
}

int web_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.max_uri_handlers = 32;
    config.recv_wait_timeout = 20;
    config.send_wait_timeout = 20;
    config.lru_purge_enable = true;
    config.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&s_httpd, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err));
        return err;
    }

    register_uri("/", HTTP_GET, root_get_handler);
    register_uri("/update", HTTP_GET, root_get_handler);
    register_uri("/api/info", HTTP_GET, info_get_handler);
    register_uri("/api/ota", HTTP_POST, ota_post_handler);
    register_uri("/api/wifi", HTTP_POST, wifi_post_handler);
    register_uri("/api/setup", HTTP_POST, setup_post_handler);
    register_uri("/api/exit-setup", HTTP_POST, exit_setup_post_handler);
    register_uri("/api/scan", HTTP_GET, scan_get_handler);
    register_uri("/api/pomo", HTTP_POST, pomo_post_handler);
    register_uri("/api/pomo-config", HTTP_POST, pomo_config_post_handler);
    register_uri("/api/brightness", HTTP_POST, brightness_post_handler);
    register_uri("/api/face", HTTP_POST, face_post_handler);
    register_uri("/api/faces", HTTP_GET, faces_get_handler);
    register_uri("/api/face-install", HTTP_POST, face_install_post_handler);
    register_uri("/api/face-delete", HTTP_POST, face_delete_post_handler);
    register_uri("/api/themes", HTTP_GET, themes_get_handler);
    register_uri("/api/theme-install", HTTP_POST, theme_install_post_handler);
    register_uri("/api/theme-apply", HTTP_POST, theme_apply_post_handler);
    register_uri("/api/theme-delete", HTTP_POST, theme_delete_post_handler);
    register_uri("/api/weather-face", HTTP_POST, weather_face_post_handler);
    register_uri("/api/language", HTTP_POST, language_post_handler);
    register_uri("/api/clock-prefs", HTTP_POST, clock_prefs_post_handler);
    register_uri("/api/screen-order", HTTP_POST, screen_order_post_handler);
    register_uri("/api/screen", HTTP_POST, screen_post_handler);
    register_uri("/api/mini-order", HTTP_POST, mini_order_post_handler);
    register_uri("/api/apps/data", HTTP_GET, apps_data_get_handler);
    register_uri("/api/apps/data", HTTP_POST, apps_data_post_handler);
    register_uri("/api/night", HTTP_POST, night_post_handler);
    register_uri("/api/weather-config", HTTP_POST, weather_config_post_handler);
    register_uri("/api/weather-geocode", HTTP_GET, weather_geocode_get_handler);
    register_uri("/api/weather-refresh", HTTP_POST, weather_refresh_post_handler);
    register_uri("/api/wifi-forget", HTTP_POST, wifi_forget_post_handler);
    register_uri("/*", HTTP_GET, captive_get_handler);

    ESP_LOGI(TAG, "HTTP server started on port 80");
    return ESP_OK;
}
