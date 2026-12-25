#include "appdata.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define JSMN_STATIC
#include "jsmn.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "appdata";

typedef struct {
    char name[9];
    char value[25];
    uint32_t expires_ms;
} app_field_t;

static app_field_t s_fields[APPDATA_MAX_FIELDS];
static SemaphoreHandle_t s_lock;
static jsmntok_t s_toks[256];

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void purge_locked(uint32_t now)
{
    for (int i = 0; i < APPDATA_MAX_FIELDS; ++i) {
        if (s_fields[i].name[0] != '\0' &&
            (int32_t)(now - s_fields[i].expires_ms) >= 0) {
            memset(&s_fields[i], 0, sizeof(s_fields[i]));
        }
    }
}

void appdata_init(void)
{
    memset(s_fields, 0, sizeof(s_fields));
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

int appdata_count(void)
{
    uint32_t now = uptime_ms();
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    purge_locked(now);
    int n = 0;
    for (int i = 0; i < APPDATA_MAX_FIELDS; ++i) {
        if (s_fields[i].name[0]) n++;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

bool appdata_get(const char *name, char *out, size_t cap)
{
    if (!name || !out || cap == 0) return false;
    out[0] = '\0';
    if (!s_lock) return false;
    uint32_t now = uptime_ms();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    purge_locked(now);
    bool found = false;
    for (int i = 0; i < APPDATA_MAX_FIELDS; ++i) {
        if (s_fields[i].name[0] && strcmp(s_fields[i].name, name) == 0) {
            snprintf(out, cap, "%s", s_fields[i].value);
            found = true;
            break;
        }
    }
    xSemaphoreGive(s_lock);
    return found;
}

static bool decode_token(const char *js, const jsmntok_t *t, char *out, size_t cap)
{
    if (!t || !out || cap == 0) return false;
    if (t->type != JSMN_STRING && t->type != JSMN_PRIMITIVE) return false;
    size_t o = 0;
    for (int i = t->start; i < t->end; ++i) {
        char c = js[i];
        if (t->type == JSMN_STRING && c == '\\' && i + 1 < t->end) {
            char e = js[++i];
            switch (e) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            default: continue;
            }
        }
        if (o + 1 >= cap) return false;
        out[o++] = c;
    }
    out[o] = '\0';
    return true;
}

static int skip_value(const jsmntok_t *t, int i)
{
    int j = i + 1;
    if (t[i].type == JSMN_OBJECT) {
        for (int k = 0; k < t[i].size; ++k) {
            j = skip_value(t, j); /* key */
            j = skip_value(t, j); /* value */
        }
    } else if (t[i].type == JSMN_ARRAY) {
        for (int k = 0; k < t[i].size; ++k) j = skip_value(t, j);
    }
    return j;
}

static bool valid_name(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > 8) return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

bool appdata_accept_json(const char *json, size_t len, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!json || len == 0) {
        if (err) snprintf(err, errcap, "empty body");
        return false;
    }
    jsmn_parser parser;
    jsmn_init(&parser);
    int ntok = jsmn_parse(&parser, json, len, s_toks, (unsigned)(sizeof(s_toks) / sizeof(s_toks[0])));
    if (ntok < 1 || s_toks[0].type != JSMN_OBJECT) {
        if (err) snprintf(err, errcap, "invalid JSON (%d)", ntok);
        return false;
    }

    int ttl = -1;
    struct { char name[9]; char value[25]; } pending[APPDATA_MAX_PER_SEND];
    int np = 0;

    int i = 1;
    for (int k = 0; k < s_toks[0].size && i < ntok; ++k) {
        char key[24];
        if (!decode_token(json, &s_toks[i], key, sizeof(key))) {
            if (err) snprintf(err, errcap, "bad key");
            return false;
        }
        int v = i + 1;
        if (strcmp(key, "ttl") == 0) {
            char vv[24];
            if (!decode_token(json, &s_toks[v], vv, sizeof(vv))) return false;
            ttl = atoi(vv);
        } else if (strcmp(key, "values") == 0) {
            if (s_toks[v].type != JSMN_OBJECT) {
                if (err) snprintf(err, errcap, "values must be an object");
                return false;
            }
            int vi = v + 1;
            for (int q = 0; q < s_toks[v].size; ++q) {
                char name[24];
                if (!decode_token(json, &s_toks[vi], name, sizeof(name))) {
                    if (err) snprintf(err, errcap, "bad field name");
                    return false;
                }
                if (!valid_name(name)) {
                    if (err) snprintf(err, errcap, "invalid field name");
                    return false;
                }
                int val = vi + 1;
                char value[64];
                if (!decode_token(json, &s_toks[val], value, sizeof(value))) {
                    if (err) snprintf(err, errcap, "bad field value");
                    return false;
                }
                size_t vl = strlen(value);
                if (vl == 0 || vl > 24) {
                    if (err) snprintf(err, errcap, "value too long");
                    return false;
                }
                if (np >= APPDATA_MAX_PER_SEND) {
                    if (err) snprintf(err, errcap, "too many fields");
                    return false;
                }
                memcpy(pending[np].name, name, strlen(name) + 1);
                memcpy(pending[np].value, value, strlen(value) + 1);
                np++;
                vi = skip_value(s_toks, val);
            }
        }
        i = skip_value(s_toks, v);
    }

    if (ttl < 10 || ttl > 86400) {
        if (err) snprintf(err, errcap, "ttl must be 10..86400");
        return false;
    }
    if (np == 0) {
        if (err) snprintf(err, errcap, "values is empty");
        return false;
    }

    if (!s_lock) return false;
    uint32_t now = uptime_ms();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    purge_locked(now);

    int needed = 0;
    for (int p = 0; p < np; ++p) {
        bool exists = false;
        for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) {
            if (s_fields[f].name[0] && strcmp(s_fields[f].name, pending[p].name) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists) needed++;
    }
    int free_slots = 0;
    for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) {
        if (s_fields[f].name[0] == '\0') free_slots++;
    }
    if (needed > free_slots) {
        xSemaphoreGive(s_lock);
        if (err) snprintf(err, errcap, "field store is full");
        return false;
    }

    uint32_t expires = now + (uint32_t)ttl * 1000u;
    for (int p = 0; p < np; ++p) {
        int slot = -1;
        for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) {
            if (s_fields[f].name[0] && strcmp(s_fields[f].name, pending[p].name) == 0) {
                slot = f;
                break;
            }
        }
        if (slot < 0) {
            for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) {
                if (s_fields[f].name[0] == '\0') {
                    slot = f;
                    break;
                }
            }
        }
        snprintf(s_fields[slot].name, sizeof(s_fields[slot].name), "%s", pending[p].name);
        snprintf(s_fields[slot].value, sizeof(s_fields[slot].value), "%s", pending[p].value);
        s_fields[slot].expires_ms = expires;
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "accepted %d field(s), ttl %d s", np, ttl);
    return true;
}

static int json_escape_into(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; p && *p; ++p) {
        if (*p == '"' || *p == '\\') {
            if (o + 2 >= cap) break;
            dst[o++] = '\\';
            dst[o++] = (char)*p;
        } else if (*p < 0x20) {
            continue;
        } else {
            if (o + 1 >= cap) break;
            dst[o++] = (char)*p;
        }
    }
    if (cap) dst[o < cap ? o : cap - 1] = '\0';
    return (int)o;
}

int appdata_to_json(char *buf, size_t cap)
{
    if (!buf || cap == 0) return -1;
    uint32_t now = uptime_ms();
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    purge_locked(now);
    int pos = snprintf(buf, cap, "{\"on\":");
    int n = 0;
    for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) if (s_fields[f].name[0]) n++;
    pos += snprintf(buf + pos, cap - pos, "%d,\"f\":[", n);
    bool first = true;
    for (int f = 0; f < APPDATA_MAX_FIELDS; ++f) {
        if (!s_fields[f].name[0]) continue;
        int32_t left = (int32_t)(s_fields[f].expires_ms - now) / 1000;
        if (left < 0) left = 0;
        char name[32], value[64];
        json_escape_into(name, sizeof(name), s_fields[f].name);
        json_escape_into(value, sizeof(value), s_fields[f].value);
        int w = snprintf(buf + pos, cap - pos, "%s[\"%s\",\"%s\",%d]",
                         first ? "" : ",", name, value, (int)left);
        if (w < 0 || (size_t)w >= cap - pos) { pos = -1; break; }
        pos += w;
        first = false;
    }
    if (pos >= 0) {
        int w = snprintf(buf + pos, cap - pos, "]}");
        if (w < 0 || (size_t)w >= cap - pos) pos = -1; else pos += w;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return pos;
}
