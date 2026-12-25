#include "facepack.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define JSMN_STATIC
#include "jsmn.h"

#include "appdata.h"
#include "board.h"
#include "display.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i18n.h"
#include "pomodoro.h"
#include "settings.h"
#include "storage.h"
#include "weather.h"
#include "wifi.h"

static const char *TAG = "facepack";

#define FP_MAX_TOKENS   1024
#define FP_MAX_LAYERS   24
#define FP_MAX_SPRITES  3
#define FP_SPRITE_DIM   24
#define FP_MAX_TEXT     96
#define FP_MAX_WHEN     64
#define FP_MAX_PAL      15
#define FP_DATA_URL_MAX 220
#define FP_DATA_TOKEN_MAX 160
#define FP_DATA_HEADER_MAX 40
#define FP_DATA_PREFIX_MAX 24
#define FP_DATA_BODY_MAX 8192
#define FP_DATA_TOKENS 512
#define FP_SELECT_MAX_MATCH 2
#define FP_SELECT_MAX_FIELDS 4
#define FP_SELECT_KEY_MAX 24
#define FP_SELECT_VALUE_MAX 48
#define FP_SELECT_INTO_MAX 24
#define FP_SELECT_STACK 16

enum {
    FP_KIND_UNSET = 255,
};

static const uint16_t FP_BG = (uint16_t)(((11 & 0xF8) << 8) | ((15 & 0xFC) << 3) | (20 >> 3));

typedef enum {
    FP_RECT = 1,
    FP_LINE,
    FP_TEXT,
    FP_SPRITE,
    FP_CIRCLE,
    FP_BAR,
    FP_TABLE,
} fp_type_t;

typedef struct {
    uint8_t type;
    uint8_t align;
    uint8_t size;
    uint8_t has_color;
    uint8_t has_stroke;
    uint8_t has_track;
    uint8_t max_set;
    uint8_t value_var; /* 0 literal, 1 sec, 2 min, 3 hour, 4 focos, 5 hum */
    int16_t x, y, w, h, r, x2, y2;
    int32_t value, max;
    uint16_t color;
    uint16_t stroke;
    uint16_t track;
    char text[FP_MAX_TEXT];
    char when[FP_MAX_WHEN];
    char sprite[16];
    char value_ref[48];
    char max_ref[48];
    char path[48];
    uint8_t rows;
    int16_t row_h;
} fp_layer_t;

typedef struct {
    char name[16];
    uint8_t w, h, pal_count;
    char pal_keys[FP_MAX_PAL];
    uint16_t pal[FP_MAX_PAL];
    uint8_t px[FP_SPRITE_DIM * FP_SPRITE_DIM];
} fp_sprite_t;

/* Optional generic projection for large JSON trees.  The stream parser
 * walks every object recursively, matches objects by scalar string fields
 * and emits matching objects as a compact array understood by {json.*}. */
typedef struct {
    uint8_t n_match, n_fields;
    char match_key[FP_SELECT_MAX_MATCH][FP_SELECT_KEY_MAX];
    char match_val[FP_SELECT_MAX_MATCH][FP_SELECT_VALUE_MAX];
    char field_src[FP_SELECT_MAX_FIELDS][FP_SELECT_KEY_MAX];
    char field_dst[FP_SELECT_MAX_FIELDS][FP_SELECT_KEY_MAX];
    char into[FP_SELECT_INTO_MAX];
} fp_select_t;

typedef struct {
    char id[FACEPACK_MAX_ID];
    char name[40];
    uint16_t bg;
    bool uses_external;
    char data_url[FP_DATA_URL_MAX];
    char data_token[FP_DATA_TOKEN_MAX];
    char data_header[FP_DATA_HEADER_MAX];
    char data_prefix[FP_DATA_PREFIX_MAX];
    uint16_t data_refresh_s;
    fp_select_t select;
    uint8_t kind;
    uint8_t n_layers, n_sprites;
    fp_layer_t layers[FP_MAX_LAYERS];
    fp_sprite_t sprites[FP_MAX_SPRITES];
} facepack_t;

static facepack_t s_active;
static bool s_active_ok;
static bool s_tried;
static char s_last_req[FACEPACK_MAX_ID];

typedef struct {
    char url[FP_DATA_URL_MAX];
    char token[FP_DATA_TOKEN_MAX];
    char header[FP_DATA_HEADER_MAX];
    char prefix[FP_DATA_PREFIX_MAX];
    uint16_t refresh_s;
    fp_select_t select;
} fp_data_src_t;

static SemaphoreHandle_t s_data_lock;
static TaskHandle_t s_data_task;
static fp_data_src_t s_data_src;
static bool s_data_src_active;
static uint32_t s_data_gen;
static uint32_t s_data_attempted_ms;
static char *s_data_body;
static jsmntok_t *s_data_toks;
static int s_data_ntok;

static bool fp_json_get(const char *path, char *out, size_t cap);
static int fp_json_array_count(const char *path);

static uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static bool parse_color(const char *s, uint16_t *out)
{
    if (!s || !*s) return false;
    if (s[0] == '#') {
        size_t n = strlen(s);
        if (n != 7) return false;
        char *end = NULL;
        unsigned long v = strtoul(s + 1, &end, 16);
        if (!end || *end != '\0') return false;
        *out = rgb565((int)((v >> 16) & 0xFF), (int)((v >> 8) & 0xFF), (int)(v & 0xFF));
        return true;
    }
    if (strcmp(s, "accent") == 0) { *out = rgb565(255, 90, 71); return true; }
    if (strcmp(s, "text") == 0) { *out = rgb565(236, 231, 220); return true; }
    if (strcmp(s, "muted") == 0) { *out = rgb565(125, 143, 162); return true; }
    if (strcmp(s, "dim") == 0) { *out = rgb565(38, 52, 66); return true; }
    if (strcmp(s, "card") == 0) { *out = rgb565(19, 28, 39); return true; }
    if (strcmp(s, "card2") == 0) { *out = rgb565(26, 36, 48); return true; }
    if (strcmp(s, "bg") == 0) { *out = FP_BG; return true; }
    if (strcmp(s, "work") == 0) { *out = rgb565(255, 90, 71); return true; }
    if (strcmp(s, "short") == 0) { *out = rgb565(90, 200, 137); return true; }
    if (strcmp(s, "long") == 0) { *out = rgb565(0, 180, 255); return true; }
    if (strcmp(s, "sun") == 0) { *out = rgb565(255, 180, 100); return true; }
    if (strcmp(s, "cloud") == 0) { *out = rgb565(200, 210, 220); return true; }
    if (strcmp(s, "rain") == 0) { *out = rgb565(0, 220, 255); return true; }
    if (strcmp(s, "white") == 0) { *out = 0xFFFF; return true; }
    if (strcmp(s, "black") == 0) { *out = 0x0000; return true; }
    return false;
}

static int skip_value(const jsmntok_t *t, int i)
{
    int j = i + 1;
    if (t[i].type == JSMN_OBJECT) {
        for (int k = 0; k < t[i].size; ++k) {
            j = skip_value(t, j);
            j = skip_value(t, j);
        }
    } else if (t[i].type == JSMN_ARRAY) {
        for (int k = 0; k < t[i].size; ++k) j = skip_value(t, j);
    }
    return j;
}

static bool tok_copy(const char *js, const jsmntok_t *t, char *out, size_t cap)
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
            default: c = '?'; break;
            }
        }
        if (o + 1 >= cap) return false;
        out[o++] = c;
    }
    out[o] = '\0';
    return true;
}

static bool tok_str_eq(const char *js, const jsmntok_t *t, const char *want)
{
    char tmp[64];
    if (!tok_copy(js, t, tmp, sizeof(tmp))) return false;
    return strcmp(tmp, want) == 0;
}

static bool tok_int(const char *js, const jsmntok_t *t, int *out)
{
    char tmp[32];
    if (!tok_copy(js, t, tmp, sizeof(tmp))) return false;
    char *end = NULL;
    long v = strtol(tmp, &end, 10);
    if (end == tmp || !end || *end != '\0') return false;
    *out = (int)v;
    return true;
}

static int obj_get(const char *js, const jsmntok_t *t, int obj, const char *key)
{
    if (obj < 0 || t[obj].type != JSMN_OBJECT) return -1;
    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        if (i + 1 >= 1000000) break;
        if (t[i].type == JSMN_STRING && tok_str_eq(js, &t[i], key)) return i + 1;
        i = skip_value(t, i + 1);
    }
    return -1;
}

static void seterr(char *err, size_t cap, const char *msg)
{
    if (err && cap) snprintf(err, cap, "%s", msg);
}

static bool parse_color_tok(const char *js, const jsmntok_t *t, uint16_t *out)
{
    char buf[24];
    if (!tok_copy(js, t, buf, sizeof(buf))) return false;
    return parse_color(buf, out);
}

static int parse_px_rows(const char *js, const jsmntok_t *t, int arr, fp_sprite_t *sp,
                         char *err, size_t errcap)
{
    if (t[arr].type != JSMN_ARRAY || t[arr].size < 1 || t[arr].size > FP_SPRITE_DIM) {
        seterr(err, errcap, "sprite px must have 1..24 rows");
        return 0;
    }
    int h = t[arr].size;
    int w = -1;
    int i = arr + 1;
    for (int row = 0; row < h; ++row) {
        char line[128];
        if (t[i].type != JSMN_STRING || !tok_copy(js, &t[i], line, sizeof(line))) {
            seterr(err, errcap, "bad sprite row");
            return 0;
        }
        int len = (int)strlen(line);
        if (len < 1 || len > FP_SPRITE_DIM) {
            seterr(err, errcap, "sprite row is too wide");
            return 0;
        }
        if (w < 0) w = len;
        if (len != w) {
            seterr(err, errcap, "sprite rows have different lengths");
            return 0;
        }
        for (int x = 0; x < len; ++x) {
            char c = line[x];
            uint8_t idx = 0;
            if (c != '.') {
                for (int p = 0; p < sp->pal_count; ++p) {
                    if (sp->pal_keys[p] == c) { idx = (uint8_t)(p + 1); break; }
                }
                if (idx == 0) {
                    seterr(err, errcap, "sprite uses an unknown palette char");
                    return 0;
                }
            }
            sp->px[row * FP_SPRITE_DIM + x] = idx;
        }
        i = skip_value(t, i);
    }
    sp->w = (uint8_t)w;
    sp->h = (uint8_t)h;
    return 1;
}

static bool parse_sprite(const char *js, const jsmntok_t *t, int si, const char *name,
                         const jsmntok_t *toks, int ntok, fp_sprite_t *sp,
                         char *err, size_t errcap)
{
    (void)toks;
    (void)ntok;
    memset(sp, 0, sizeof(*sp));
    snprintf(sp->name, sizeof(sp->name), "%s", name);
    if (t[si].type != JSMN_OBJECT) {
        seterr(err, errcap, "sprite must be an object");
        return false;
    }
    int v = obj_get(js, t, si, "pal");
    if (v < 0 || t[v].type != JSMN_OBJECT) {
        seterr(err, errcap, "sprite needs pal");
        return false;
    }
    int i = v + 1;
    for (int k = 0; k < t[v].size && sp->pal_count < FP_MAX_PAL; ++k) {
        char key[8];
        if (!tok_copy(js, &t[i], key, sizeof(key)) || key[0] == '\0' || key[1] != '\0') {
            seterr(err, errcap, "sprite palette key must be one character");
            return false;
        }
        int vi = i + 1;
        uint16_t color;
        if (t[vi].type != JSMN_STRING || !parse_color_tok(js, &t[vi], &color)) {
            seterr(err, errcap, "bad sprite palette color");
            return false;
        }
        sp->pal_keys[sp->pal_count] = key[0];
        sp->pal[sp->pal_count] = color;
        sp->pal_count++;
        i = skip_value(t, vi);
    }
    if (sp->pal_count == 0) {
        seterr(err, errcap, "empty sprite palette");
        return false;
    }
    int px = obj_get(js, t, si, "px");
    if (px >= 0) {
        if (!parse_px_rows(js, t, px, sp, err, errcap)) return false;
    } else {
        int frames = obj_get(js, t, si, "frames");
        if (frames < 0 || t[frames].type != JSMN_ARRAY || t[frames].size < 1) {
            seterr(err, errcap, "sprite needs px (or frames)");
            return false;
        }
        /* Animation is not implemented yet; use the first frame. */
        if (!parse_px_rows(js, t, frames + 1, sp, err, errcap)) return false;
    }
    return sp->w > 0 && sp->h > 0;
}

/* Original gallery text may be {"pt": "...", "en": "...", "es": "..."}.
 * Pick the closest language, then fall back to English/Portuguese. */
static bool copy_text_choice(const char *js, const jsmntok_t *t, int v,
                             char *out, size_t cap)
{
    if (t[v].type == JSMN_STRING) return tok_copy(js, &t[v], out, cap);
    if (t[v].type != JSMN_OBJECT) return false;
    const char *pref[3];
    if (g_settings.language == 5) { pref[0] = "es"; pref[1] = "en"; pref[2] = "pt"; }
    else if (g_settings.language == 4) { pref[0] = "pt"; pref[1] = "en"; pref[2] = "es"; }
    else { pref[0] = "en"; pref[1] = "es"; pref[2] = "pt"; }
    for (int i = 0; i < 3; ++i) {
        int k = obj_get(js, t, v, pref[i]);
        if (k >= 0 && t[k].type == JSMN_STRING && tok_copy(js, &t[k], out, cap)) return true;
    }
    return false;
}

static bool parse_layer(const char *js, const jsmntok_t *t, int obj, fp_layer_t *l,
                        char *err, size_t errcap)
{
    memset(l, 0, sizeof(*l));
    l->color = rgb565(236, 231, 220);
    l->stroke = 0;
    l->track = rgb565(38, 52, 66);
    l->max = 100;
    l->size = 1;
    int type_idx = obj_get(js, t, obj, "type");
    char type[20] = "";
    if (type_idx < 0 || !tok_copy(js, &t[type_idx], type, sizeof(type))) {
        seterr(err, errcap, "layer has no type");
        return false;
    }
    if (strcmp(type, "rect") == 0) l->type = FP_RECT;
    else if (strcmp(type, "line") == 0) l->type = FP_LINE;
    else if (strcmp(type, "text") == 0) l->type = FP_TEXT;
    else if (strcmp(type, "sprite") == 0) l->type = FP_SPRITE;
    else if (strcmp(type, "circle") == 0) l->type = FP_CIRCLE;
    else if (strcmp(type, "bar") == 0) l->type = FP_BAR;
    else if (strcmp(type, "table") == 0) l->type = FP_TABLE;
    else {
        snprintf(err, errcap, "unsupported layer type '%s'", type);
        return false;
    }

    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        char key[24];
        if (!tok_copy(js, &t[i], key, sizeof(key))) {
            seterr(err, errcap, "bad layer key");
            return false;
        }
        int v = i + 1;
        int iv;
        if (strcmp(key, "type") == 0) {
            /* already read */
        } else if (strcmp(key, "x") == 0 && tok_int(js, &t[v], &iv)) l->x = (int16_t)iv;
        else if (strcmp(key, "y") == 0 && tok_int(js, &t[v], &iv)) l->y = (int16_t)iv;
        else if (strcmp(key, "w") == 0 && tok_int(js, &t[v], &iv)) l->w = (int16_t)iv;
        else if (strcmp(key, "h") == 0 && tok_int(js, &t[v], &iv)) l->h = (int16_t)iv;
        else if (strcmp(key, "r") == 0 && tok_int(js, &t[v], &iv)) l->r = (int16_t)iv;
        else if (strcmp(key, "x2") == 0 && tok_int(js, &t[v], &iv)) l->x2 = (int16_t)iv;
        else if (strcmp(key, "y2") == 0 && tok_int(js, &t[v], &iv)) l->y2 = (int16_t)iv;
        else if (strcmp(key, "size") == 0 && tok_int(js, &t[v], &iv)) {
            if (iv < 1) iv = 1;
            if (iv > 8) iv = 8;
            l->size = (uint8_t)iv;
        } else if (strcmp(key, "color") == 0) {
            if (parse_color_tok(js, &t[v], &l->color)) l->has_color = 1;
            else { seterr(err, errcap, "bad color"); return false; }
        } else if (strcmp(key, "stroke") == 0) {
            if (parse_color_tok(js, &t[v], &l->stroke)) l->has_stroke = 1;
            else { seterr(err, errcap, "bad stroke color"); return false; }
        } else if (strcmp(key, "track") == 0) {
            if (parse_color_tok(js, &t[v], &l->track)) l->has_track = 1;
            else { seterr(err, errcap, "bad track color"); return false; }
        } else if (strcmp(key, "text") == 0) {
            if (!copy_text_choice(js, t, v, l->text, sizeof(l->text))) {
                seterr(err, errcap, "text must be a string or language object (up to 63 bytes)");
                return false;
            }
            if (strstr(l->text, "{x.")) {
                /* uses_external is detected on the whole package after parsing. */
            }
        } else if (strcmp(key, "font") == 0) {
            char font[20];
            if (!tok_copy(js, &t[v], font, sizeof(font))) return false;
            if (strcmp(font, "pixel") != 0) {
                snprintf(err, errcap, "unsupported font '%s' (use pixel)", font);
                return false;
            }
        } else if (strcmp(key, "align") == 0) {
            char a[12];
            if (!tok_copy(js, &t[v], a, sizeof(a))) return false;
            if (strcmp(a, "center") == 0) l->align = 1;
            else if (strcmp(a, "right") == 0) l->align = 2;
            else l->align = 0;
        } else if (strcmp(key, "sprite") == 0) {
            if (!tok_copy(js, &t[v], l->sprite, sizeof(l->sprite))) return false;
        } else if (strcmp(key, "path") == 0) {
            if (!tok_copy(js, &t[v], l->path, sizeof(l->path))) return false;
        } else if (strcmp(key, "rows") == 0 && tok_int(js, &t[v], &iv)) {
            if (iv < 1) iv = 1;
    if (iv > 16) iv = 16;
            l->rows = (uint8_t)iv;
        } else if (strcmp(key, "row_height") == 0 && tok_int(js, &t[v], &iv)) {
            if (iv < 6) iv = 6;
            if (iv > 160) iv = 160;
            l->row_h = (int16_t)iv;
        } else if (strcmp(key, "when") == 0) {
            if (!tok_copy(js, &t[v], l->when, sizeof(l->when))) {
                seterr(err, errcap, "when is too long");
                return false;
            }
        } else if ((strcmp(key, "value") == 0 || strcmp(key, "max") == 0)) {
            char vb[64];
            if (!tok_copy(js, &t[v], vb, sizeof(vb))) return false;
            int dest = (key[0] == 'v') ? 0 : 1;
            if (strncmp(vb, "x.", 2) == 0 || strncmp(vb, "json.", 5) == 0) {
                char *dst = dest ? l->max_ref : l->value_ref;
                size_t n = strlen(vb);
                if (n >= 48) n = 47;
                memcpy(dst, vb, n);
                dst[n] = '\0';
            } else if (!dest) {
                l->value_var = 0;
                if (strcmp(vb, "sec") == 0) l->value_var = 1;
                else if (strcmp(vb, "min") == 0) l->value_var = 2;
                else if (strcmp(vb, "hour") == 0) l->value_var = 3;
                else if (strcmp(vb, "focos") == 0) l->value_var = 4;
                else if (strcmp(vb, "hum") == 0) l->value_var = 5;
                if (l->value_var == 0) l->value = atoi(vb);
            } else {
                int n = atoi(vb);
                if (n > 0) { l->max = n; l->max_set = 1; }
            }
        }
        i = skip_value(t, v);
    }
    if (l->type == FP_TEXT && l->text[0] == '\0') {
        seterr(err, errcap, "text layer is empty");
        return false;
    }
    if (l->type == FP_SPRITE && l->sprite[0] == '\0') {
        seterr(err, errcap, "sprite layer has no sprite name");
        return false;
    }
    if (l->type == FP_TABLE) {
        if (l->text[0] == '\0') {
            seterr(err, errcap, "table layer needs a text template");
            return false;
        }
        if (l->rows == 0) l->rows = 3;
        if (l->row_h == 0) l->row_h = 20;
    }
    return true;
}

static bool parse_select(const char *js, const jsmntok_t *t, int v,
                         fp_select_t *out, char *err, size_t errcap)
{
    if (t[v].type != JSMN_OBJECT) {
        seterr(err, errcap, "data.select must be an object");
        return false;
    }
    int into = obj_get(js, t, v, "into");
    if (into >= 0 && !tok_copy(js, &t[into], out->into, sizeof(out->into))) {
        seterr(err, errcap, "data.select.into is too long");
        return false;
    }
    int match = obj_get(js, t, v, "match");
    if (match >= 0) {
        if (t[match].type != JSMN_OBJECT) {
            seterr(err, errcap, "data.select.match must be an object");
            return false;
        }
        int i = match + 1;
        for (int k = 0; k < t[match].size; ++k) {
            if (out->n_match >= FP_SELECT_MAX_MATCH) {
                seterr(err, errcap, "too many data.select.match keys (max 2)");
                return false;
            }
            if (!tok_copy(js, &t[i], out->match_key[out->n_match], sizeof(out->match_key[0])) ||
                !tok_copy(js, &t[i + 1], out->match_val[out->n_match], sizeof(out->match_val[0]))) {
                seterr(err, errcap, "data.select.match key/value is too long");
                return false;
            }
            out->n_match++;
            i = skip_value(t, i + 1);
        }
    }
    int fields = obj_get(js, t, v, "fields");
    if (fields < 0 || t[fields].type != JSMN_OBJECT) {
        seterr(err, errcap, "data.select.fields must be an object");
        return false;
    }
    int i = fields + 1;
    for (int k = 0; k < t[fields].size; ++k) {
        if (out->n_fields >= FP_SELECT_MAX_FIELDS) {
            seterr(err, errcap, "too many data.select.fields (max 4)");
            return false;
        }
        if (!tok_copy(js, &t[i], out->field_dst[out->n_fields], sizeof(out->field_dst[0])) ||
            !tok_copy(js, &t[i + 1], out->field_src[out->n_fields], sizeof(out->field_src[0]))) {
            seterr(err, errcap, "data.select field mapping is too long");
            return false;
        }
        out->n_fields++;
        i = skip_value(t, i + 1);
    }
    if (out->n_fields == 0) {
        seterr(err, errcap, "data.select.fields is empty");
        return false;
    }
    return true;
}

static bool fp_parse(const char *js, size_t len, facepack_t *out, char *err, size_t errcap)
{
    memset(out, 0, sizeof(*out));
    out->bg = FP_BG;
    out->kind = FP_KIND_UNSET;
    out->data_refresh_s = 300;
    snprintf(out->select.into, sizeof(out->select.into), "%s", "items");
    snprintf(out->data_header, sizeof(out->data_header), "%s", "Authorization");
    snprintf(out->data_prefix, sizeof(out->data_prefix), "%s", "Bearer ");
    if (err && errcap) err[0] = '\0';
    if (len >= FACEPACK_MAX_JSON) {
        seterr(err, errcap, "package is too large (max 24575 bytes)");
        return false;
    }
    jsmntok_t *t = calloc(FP_MAX_TOKENS, sizeof(*t));
    if (!t) {
        seterr(err, errcap, "out of memory for parser");
        return false;
    }
    jsmn_parser p;
    jsmn_init(&p);
    int n = jsmn_parse(&p, js, len, t, FP_MAX_TOKENS);
    if (n < 1 || t[0].type != JSMN_OBJECT) {
        snprintf(err, errcap, "invalid JSON (code %d)", n);
        free(t);
        return false;
    }

    bool ok = false;
    do {
        int v = obj_get(js, t, 0, "id");
        if (v < 0 || !tok_copy(js, &t[v], out->id, sizeof(out->id))) {
            seterr(err, errcap, "missing/invalid id");
            break;
        }
        v = obj_get(js, t, 0, "name");
        if (v >= 0) tok_copy(js, &t[v], out->name, sizeof(out->name));
        if (out->name[0] == '\0') snprintf(out->name, sizeof(out->name), "%s", out->id);
        v = obj_get(js, t, 0, "kind");
        if (v >= 0) {
            char kind[16];
            if (!tok_copy(js, &t[v], kind, sizeof(kind))) {
                seterr(err, errcap, "bad package kind");
                break;
            }
            if (strcmp(kind, "clock") == 0) out->kind = FACEPACK_KIND_CLOCK;
            else if (strcmp(kind, "app") == 0) out->kind = FACEPACK_KIND_APP;
            else if (strcmp(kind, "weather") == 0) out->kind = FACEPACK_KIND_WEATHER;
            else {
                seterr(err, errcap, "kind must be clock, app or weather");
                break;
            }
        }
        v = obj_get(js, t, 0, "bg");
        if (v >= 0) {
            uint16_t c;
            if (!parse_color_tok(js, &t[v], &c)) {
                seterr(err, errcap, "bad bg color");
                break;
            }
            out->bg = c;
        }

        v = obj_get(js, t, 0, "data");
        if (v >= 0) {
            if (t[v].type != JSMN_OBJECT) {
                seterr(err, errcap, "data must be an object");
                break;
            }
            int u = obj_get(js, t, v, "url");
            if (u >= 0 && !tok_copy(js, &t[u], out->data_url, sizeof(out->data_url))) {
                seterr(err, errcap, "data.url is too long");
                break;
            }
            u = obj_get(js, t, v, "token");
            if (u >= 0 && !tok_copy(js, &t[u], out->data_token, sizeof(out->data_token))) {
                seterr(err, errcap, "data.token is too long");
                break;
            }
            u = obj_get(js, t, v, "token_header");
            if (u >= 0 && !tok_copy(js, &t[u], out->data_header, sizeof(out->data_header))) {
                seterr(err, errcap, "data.token_header is too long");
                break;
            }
            u = obj_get(js, t, v, "token_prefix");
            if (u >= 0 && !tok_copy(js, &t[u], out->data_prefix, sizeof(out->data_prefix))) {
                seterr(err, errcap, "data.token_prefix is too long");
                break;
            }
            u = obj_get(js, t, v, "select");
            if (u >= 0 && !parse_select(js, t, u, &out->select, err, errcap)) break;
            u = obj_get(js, t, v, "refresh");
            int rv = 0;
            if (u >= 0 && tok_int(js, &t[u], &rv)) {
                if (rv < 5) rv = 5;
                if (rv > 86400) rv = 86400;
                out->data_refresh_s = (uint16_t)rv;
            }
            if (out->data_url[0] &&
                strncmp(out->data_url, "http://", 7) != 0 &&
                strncmp(out->data_url, "https://", 8) != 0) {
                seterr(err, errcap, "data.url must start with http:// or https://");
                break;
            }
        }

        int sprites = obj_get(js, t, 0, "sprites");
        if (sprites >= 0) {
            if (t[sprites].type != JSMN_OBJECT) {
                seterr(err, errcap, "sprites must be an object");
                break;
            }
            int i = sprites + 1;
            bool bad = false;
            for (int k = 0; k < t[sprites].size; ++k) {
                char sname[16];
                if (!tok_copy(js, &t[i], sname, sizeof(sname))) { seterr(err, errcap, "bad sprite name"); bad = true; break; }
                if (out->n_sprites >= FP_MAX_SPRITES) { seterr(err, errcap, "too many sprites (max 3)"); bad = true; break; }
                if (!parse_sprite(js, t, i + 1, sname, t, n, &out->sprites[out->n_sprites], err, errcap)) {
                    bad = true;
                    break;
                }
                out->n_sprites++;
                i = skip_value(t, i + 1);
            }
            if (bad) break;
        }

        int layers = obj_get(js, t, 0, "layers");
        if (layers < 0 || t[layers].type != JSMN_ARRAY) {
            seterr(err, errcap, "layers must be an array");
            break;
        }
        if (t[layers].size > FP_MAX_LAYERS) {
            seterr(err, errcap, "too many layers (max 24)");
            break;
        }
        int i = layers + 1;
        bool bad = false;
        for (int k = 0; k < t[layers].size; ++k) {
            if (!parse_layer(js, t, i, &out->layers[out->n_layers], err, errcap)) {
                bad = true;
                break;
            }
            if (out->layers[out->n_layers].text[0] &&
                (strstr(out->layers[out->n_layers].text, "{x.") ||
                 strstr(out->layers[out->n_layers].text, "{t.") ||
                 strstr(out->layers[out->n_layers].text, "{json.") ||
                 strstr(out->layers[out->n_layers].text, "{j.") ||
                 strstr(out->layers[out->n_layers].text, "{r.") ||
                 strstr(out->layers[out->n_layers].text, "{row."))) {
                out->uses_external = true;
            }
            if (out->data_url[0]) out->uses_external = true;
            const char *w = out->layers[out->n_layers].when;
            if (w[0] == 'x' || (w[0] == '!' && w[1] == 'x')) out->uses_external = true;
            if (out->layers[out->n_layers].value_ref[0] || out->layers[out->n_layers].max_ref[0]) {
                out->uses_external = true;
            }
            out->n_layers++;
            i = skip_value(t, i);
        }
        if (bad) break;
        if (out->n_layers == 0) {
            seterr(err, errcap, "layers is empty");
            break;
        }
        if (out->kind == FP_KIND_UNSET)
            out->kind = out->uses_external ? FACEPACK_KIND_APP : FACEPACK_KIND_CLOCK;
        ok = true;
    } while (0);

    free(t);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Rendering helpers                                                   */
/* ------------------------------------------------------------------ */

static int fp_streak(void)
{
    pomo_day_t w[7];
    pomodoro_week(w);
    int i = 6;
    if (w[i].count == 0) i--;
    int n = 0;
    while (i >= 0 && w[i].count > 0) {
        n++;
        i--;
    }
    return n;
}

static bool weather_rain(int code)
{
    return (code >= 51 && code <= 67) || (code >= 80 && code <= 82) ||
           (code >= 95 && code <= 99) || (code >= 71 && code <= 77) ||
           code == 85 || code == 86;
}

static bool fp_cond(const char *s, time_t now, const struct tm *tm, bool valid,
                    const pomo_snapshot_t *snap)
{
    if (!s || !*s) return true;
    bool neg = false;
    const char *c = s;
    if (*c == '!') { neg = true; c++; }
    bool res = false;
    if (strncmp(c, "x.", 2) == 0) {
        char expr[32];
        snprintf(expr, sizeof(expr), "%s", c);
        char *eq = strchr(expr, '=');
        char val[32] = "";
        if (eq) {
            *eq = '\0';
            appdata_get(expr + 2, val, sizeof(val));
            res = val[0] && strcmp(val, eq + 1) == 0;
        } else {
            res = appdata_get(expr + 2, val, sizeof(val)) &&
                  val[0] != '\0' && strcmp(val, "0") != 0;
        }
        return neg ? !res : res;
    }
    if (strncmp(c, "json.", 5) == 0 || strncmp(c, "j.", 2) == 0) {
        char expr[80];
        snprintf(expr, sizeof(expr), "%s", c);
        char *op = strpbrk(expr + (c[1] == 's' ? 5 : 2), "=<>");
        int opkind = 0;
        const char *needle = NULL;
        if (op) {
            if (*op == '=') opkind = 0;
            else if (*op == '<') opkind = 1;
            else if (*op == '>') opkind = 2;
            needle = op + 1;
            if (*op != '=' && *needle == '=') {
                opkind += 2; /* <= or >= */
                ++needle;
            }
            *op = '\0';
        }
        char val[64];
        bool got = fp_json_get(expr + (c[1] == 's' ? 5 : 2), val, sizeof(val));
        if (!got) res = false;
        else if (!op) {
            char *end = NULL;
            double dv = strtod(val, &end);
            if (end != val && end && *end == '\0') res = dv != 0.0;
            else res = val[0] != '\0' && strcmp(val, "false") != 0 &&
                        strcmp(val, "null") != 0;
        } else if (opkind == 0) {
            res = strcmp(val, needle) == 0;
        } else {
            char *e1 = NULL, *e2 = NULL;
            double a = strtod(val, &e1), b = strtod(needle, &e2);
            if (e1 == val || e2 == needle) res = false;
            else if (opkind == 1) res = a < b;
            else if (opkind == 2) res = a > b;
            else if (opkind == 3) res = a <= b;
            else res = a >= b;
        }
        return neg ? !res : res;
    }
    weather_info_t wx;
    bool wx_ok = weather_get(&wx) && wx.valid;
    int hour = valid ? tm->tm_hour : 12;
    if (strcmp(c, "wifi") == 0) res = wifi_is_connected();
    else if (strcmp(c, "nowifi") == 0) res = !wifi_is_connected();
    else if (strcmp(c, "weather") == 0) res = wx_ok;
    else if (strcmp(c, "noweather") == 0) res = !wx_ok;
    else if (strcmp(c, "rain") == 0) res = wx_ok && weather_rain(wx.code);
    else if (strcmp(c, "dry") == 0) res = !(wx_ok && weather_rain(wx.code));
    else if (strcmp(c, "day") == 0) res = hour >= 6 && hour < 19;
    else if (strcmp(c, "night") == 0) res = !(hour >= 6 && hour < 19);
    else if (strcmp(c, "goal") == 0) res = g_settings.daily_goal > 0 && snap->today_count >= g_settings.daily_goal;
    else if (strcmp(c, "nogoal") == 0) res = !(g_settings.daily_goal > 0 && snap->today_count >= g_settings.daily_goal);
    else if (strcmp(c, "streak") == 0) res = fp_streak() > 0;
    else res = true;
    return neg ? !res : res;
}

static void append_str(char *out, size_t cap, size_t *o, const char *s)
{
    while (*s && *o + 1 < cap) out[(*o)++] = *s++;
    out[*o] = '\0';
}

/* ---- URL JSON data source ------------------------------------------- */

static uint32_t fp_uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static int fp_json_array_child(int cur, int index)
{
    if (!s_data_toks || cur < 0 || s_data_toks[cur].type != JSMN_ARRAY) return -1;
    if (index < 0 || index >= s_data_toks[cur].size) return -1;
    int c = cur + 1;
    for (int i = 0; i < index; ++i) c = skip_value(s_data_toks, c);
    return c;
}

static int fp_json_resolve_locked(const char *path)
{
    if (!s_data_body || !s_data_toks) return -1;
    int cur = 0;
    const char *p = path ? path : "";
    while (*p) {
        while (*p == '.') ++p;
        if (!*p) break;
        if (*p == '[') {
            ++p;
            int index = 0;
            bool any = false;
            while (*p >= '0' && *p <= '9') {
                index = index * 10 + (*p - '0');
                any = true;
                ++p;
            }
            if (!any || *p != ']') return -1;
            ++p;
            cur = fp_json_array_child(cur, index);
            if (cur < 0) return -1;
        } else {
            const char *start = p;
            while (*p && *p != '.' && *p != '[') ++p;
            int len = (int)(p - start);
            if (len <= 0 || len >= 64) return -1;
            if (s_data_toks[cur].type != JSMN_OBJECT) return -1;
            char key[64];
            memcpy(key, start, (size_t)len);
            key[len] = '\0';
            cur = obj_get(s_data_body, s_data_toks, cur, key);
            if (cur < 0) return -1;
        }
    }
    return cur;
}

static bool fp_json_get(const char *path, char *out, size_t cap)
{
    if (!s_data_lock || !out || cap == 0) return false;
    if (cap) out[0] = '\0';
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    int idx = fp_json_resolve_locked(path);
    bool ok = false;
    if (idx >= 0 && (s_data_toks[idx].type == JSMN_STRING ||
                     s_data_toks[idx].type == JSMN_PRIMITIVE)) {
        char val[256];
        if (tok_copy(s_data_body, &s_data_toks[idx], val, sizeof(val))) {
            if (!(s_data_toks[idx].type == JSMN_PRIMITIVE && strcmp(val, "null") == 0)) {
                snprintf(out, cap, "%s", val);
                ok = true;
            }
        }
    }
    xSemaphoreGive(s_data_lock);
    return ok;
}

static int fp_json_array_count(const char *path)
{
    if (!s_data_lock) return -1;
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    int idx = fp_json_resolve_locked(path);
    int count = (idx >= 0 && s_data_toks[idx].type == JSMN_ARRAY)
                ? s_data_toks[idx].size : -1;
    xSemaphoreGive(s_data_lock);
    return count;
}

static bool fp_data_source_matches(const fp_data_src_t *a, const fp_data_src_t *b)
{
    return strcmp(a->url, b->url) == 0 &&
           strcmp(a->token, b->token) == 0 &&
           strcmp(a->header, b->header) == 0 &&
           strcmp(a->prefix, b->prefix) == 0 &&
           a->refresh_s == b->refresh_s &&
           memcmp(&a->select, &b->select, sizeof(a->select)) == 0;
}

static void fp_data_update_source(void)
{
    if (!s_data_lock) return;
    fp_data_src_t ns;
    memset(&ns, 0, sizeof(ns));
    if (s_active_ok && s_active.data_url[0]) {
        snprintf(ns.url, sizeof(ns.url), "%s", s_active.data_url);
        snprintf(ns.token, sizeof(ns.token), "%s", s_active.data_token);
        snprintf(ns.header, sizeof(ns.header), "%s", s_active.data_header);
        snprintf(ns.prefix, sizeof(ns.prefix), "%s", s_active.data_prefix);
        ns.refresh_s = s_active.data_refresh_s ? s_active.data_refresh_s : 300;
        ns.select = s_active.select;
    }
    bool changed = false;
    xSemaphoreTake(s_data_lock, portMAX_DELAY);
    if (!fp_data_source_matches(&ns, &s_data_src)) {
        s_data_src = ns;
        s_data_src_active = ns.url[0] != '\0';
        s_data_gen++;
        s_data_attempted_ms = 0;
        free(s_data_body);
        free(s_data_toks);
        s_data_body = NULL;
        s_data_toks = NULL;
        s_data_ntok = 0;
        changed = true;
    }
    xSemaphoreGive(s_data_lock);
    if (changed && s_data_task) xTaskNotifyGive(s_data_task);
}

static bool fp_data_http_get(const fp_data_src_t *src, char **out, int *out_len)
{
    esp_http_client_config_t config = {
        .url = src->url,
        .timeout_ms = 10000,
        .buffer_size = 1024,
        .buffer_size_tx = 256,
        .keep_alive_enable = false,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    esp_http_client_set_header(client, "Accept", "application/json");
    if (src->token[0] && src->header[0]) {
        char hv[FP_DATA_TOKEN_MAX + FP_DATA_PREFIX_MAX];
        snprintf(hv, sizeof(hv), "%s%s", src->prefix, src->token);
        esp_http_client_set_header(client, src->header, hv);
    }
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "data open: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }
    esp_http_client_fetch_headers(client);
    char *body = malloc(FP_DATA_BODY_MAX + 1);
    if (!body) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return false;
    }
    int total = 0;
    for (;;) {
        if (total >= FP_DATA_BODY_MAX) break;
        int n = esp_http_client_read(client, body + total, FP_DATA_BODY_MAX - total);
        if (n <= 0) break;
        total += n;
    }
    body[total] = '\0';
    int status = esp_http_client_get_status_code(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (status != 200 || total == 0) {
        ESP_LOGW(TAG, "data HTTP status %d, %d bytes", status, total);
        free(body);
        return false;
    }
    *out = body;
    *out_len = total;
    return true;
}

/* ---- Large JSON streaming projection -----------------------------------
 * A full LHM tree is ~73 KB and ~6500 jsmn tokens, too much for the ESP32
 * heap next to the UI.  `data.select` is a generic, package-defined query
 * instead of a format-specific parser: walk every object recursively, match
 * it by up to two direct string fields, and copy up to four matched fields
 * into a compact array.  Example for LHM:
 *   "select": {"match":{"Type":"Temperature"},
 *              "fields":{"name":"Text","value":"Value","id":"SensorId"},
 *              "into":"temps"}
 * The result is {"temps":[{"name":"...","value":"...","id":"..."},...]},
 * which all existing {json.path} and table layers already understand. */
typedef struct {
    uint8_t type;       /* 1 = object, 2 = array */
    uint8_t expect_key;
    char key[FP_SELECT_KEY_MAX];
    uint8_t match_mask;
    uint8_t field_mask;
    char match_val[FP_SELECT_MAX_MATCH][FP_SELECT_VALUE_MAX];
    char field_val[FP_SELECT_MAX_FIELDS][FP_SELECT_VALUE_MAX];
} fp_sel_frame_t;

typedef struct {
    const fp_select_t *cfg;
    char *out;
    size_t cap;
    int pos;
    int matched;
    bool first;
    fp_sel_frame_t st[FP_SELECT_STACK];
    int sp;
    char str[192];
    int slen;
    bool in_str, is_key, esc;
    int uni_left;
    uint32_t uni_val;
} fp_sel_parser_t;

static int sel_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void sel_add_char(fp_sel_parser_t *p, char c)
{
    if (p->slen < (int)sizeof(p->str) - 1) p->str[p->slen++] = c;
}

static void sel_add_cp(fp_sel_parser_t *p, uint32_t cp)
{
    if (cp < 0x80) sel_add_char(p, (char)cp);
    else if (cp < 0x800) {
        sel_add_char(p, (char)(0xC0 | (cp >> 6)));
        sel_add_char(p, (char)(0x80 | (cp & 0x3F)));
    } else {
        sel_add_char(p, (char)(0xE0 | (cp >> 12)));
        sel_add_char(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sel_add_char(p, (char)(0x80 | (cp & 0x3F)));
    }
}

static void sel_copy(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static bool sel_put(fp_sel_parser_t *p, char c)
{
    if (p->pos + 1 >= (int)p->cap) return false;
    p->out[p->pos++] = c;
    return true;
}

static bool sel_puts(fp_sel_parser_t *p, const char *s)
{
    while (*s) if (!sel_put(p, *s++)) return false;
    return true;
}

static bool sel_json_str(fp_sel_parser_t *p, const char *s)
{
    if (!sel_put(p, '"')) return false;
    for (const unsigned char *q = (const unsigned char *)s; *q; ++q) {
        unsigned char c = *q;
        if (c == '"' || c == '\\') {
            if (!sel_put(p, '\\') || !sel_put(p, (char)c)) return false;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            if (!sel_put(p, '\\') ||
                !sel_put(p, c == '\n' ? 'n' : c == '\r' ? 'r' : 't')) return false;
        } else if (c < 0x20) {
            char esc[8];
            snprintf(esc, sizeof(esc), "\\u%04x", c);
            if (!sel_puts(p, esc)) return false;
        } else if (!sel_put(p, (char)c)) return false;
    }
    return sel_put(p, '"');
}

static bool sel_emit(fp_sel_parser_t *p, const fp_sel_frame_t *f)
{
    if (!p->first && !sel_put(p, ',')) return false;
    p->first = false;
    if (!sel_put(p, '{')) return false;
    for (int i = 0; i < p->cfg->n_fields; ++i) {
        if (i && !sel_put(p, ',')) return false;
        if (!sel_json_str(p, p->cfg->field_dst[i]) || !sel_put(p, ':') ||
            !sel_json_str(p, f->field_val[i])) return false;
    }
    if (!sel_put(p, '}')) return false;
    p->matched++;
    return true;
}

static bool sel_finish_string(fp_sel_parser_t *p)
{
    p->str[p->slen] = '\0';
    if (p->sp <= 0) return false;
    fp_sel_frame_t *f = &p->st[p->sp - 1];
    if (p->is_key) {
        if (f->type != 1) return false;
        sel_copy(f->key, sizeof(f->key), p->str);
        f->expect_key = 0;
        return true;
    }
    if (f->type == 1) {
        for (int i = 0; i < p->cfg->n_match; ++i) {
            if (strcmp(f->key, p->cfg->match_key[i]) == 0) {
                sel_copy(f->match_val[i], sizeof(f->match_val[0]), p->str);
                f->match_mask |= (uint8_t)(1u << i);
            }
        }
        for (int i = 0; i < p->cfg->n_fields; ++i) {
            if (strcmp(f->key, p->cfg->field_src[i]) == 0) {
                sel_copy(f->field_val[i], sizeof(f->field_val[0]), p->str);
                f->field_mask |= (uint8_t)(1u << i);
            }
        }
        f->expect_key = 1;
    }
    return true;
}

static bool sel_feed_char(fp_sel_parser_t *p, char c)
{
    if (p->in_str) {
        if (p->uni_left > 0) {
            int h = sel_hex(c);
            if (h < 0) return false;
            p->uni_val = (p->uni_val << 4) | (uint32_t)h;
            if (--p->uni_left == 0) sel_add_cp(p, p->uni_val);
            return true;
        }
        if (p->esc) {
            p->esc = false;
            if (c == 'u') {
                p->uni_left = 4;
                p->uni_val = 0;
                return true;
            }
            switch (c) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            default: c = '?'; break;
            }
            sel_add_char(p, c);
            return true;
        }
        if (c == '\\') { p->esc = true; return true; }
        if (c == '"') { p->in_str = false; return sel_finish_string(p); }
        sel_add_char(p, c);
        return true;
    }

    if (c == '"') {
        if (p->sp <= 0) return false;
        p->in_str = true;
        p->is_key = p->st[p->sp - 1].type == 1 && p->st[p->sp - 1].expect_key;
        p->slen = 0;
        p->esc = false;
        return true;
    }
    if (c == '{' || c == '[') {
        if (p->sp >= FP_SELECT_STACK) return false;
        fp_sel_frame_t *f = &p->st[p->sp++];
        memset(f, 0, sizeof(*f));
        f->type = c == '{' ? 1 : 2;
        f->expect_key = 1;
        return true;
    }
    if (c == '}' || c == ']') {
        if (p->sp <= 0) return false;
        fp_sel_frame_t *f = &p->st[p->sp - 1];
        if ((c == '}') != (f->type == 1)) return false;
        if (c == '}' && p->cfg->n_fields > 0) {
            bool match = true;
            for (int i = 0; i < p->cfg->n_match; ++i) {
                if (!(f->match_mask & (1u << i)) ||
                    strcmp(f->match_val[i], p->cfg->match_val[i]) != 0) {
                    match = false;
                    break;
                }
            }
            for (int i = 0; i < p->cfg->n_fields && match; ++i)
                if (!(f->field_mask & (1u << i))) match = false;
            if (match && !sel_emit(p, f)) return false;
        }
        p->sp--;
        if (p->sp > 0 && p->st[p->sp - 1].type == 1) p->st[p->sp - 1].expect_key = 1;
        return true;
    }
    if (c == ':' || c == ',' || c == ' ' || c == '\n' || c == '\r' || c == '\t') return true;
    if (p->sp > 0 && p->st[p->sp - 1].type == 1) p->st[p->sp - 1].expect_key = 1;
    return true;
}

static bool sel_begin(fp_sel_parser_t *p, const fp_select_t *cfg, char *out, size_t cap)
{
    memset(p, 0, sizeof(*p));
    p->cfg = cfg;
    p->out = out;
    p->cap = cap;
    p->pos = 0;
    p->first = true;
    if (!sel_puts(p, "{") || !sel_json_str(p, cfg->into) || !sel_puts(p, ":[")) return false;
    p->out[p->pos] = '\0';
    return true;
}

static bool fp_data_http_get_select(const fp_data_src_t *src, char **out, int *out_len)
{
    esp_http_client_config_t config = {
        .url = src->url,
        .timeout_ms = 10000,
        .buffer_size = 1024,
        .buffer_size_tx = 256,
        .keep_alive_enable = false,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    fp_sel_parser_t *p = calloc(1, sizeof(*p));
    char *result = malloc(FP_DATA_BODY_MAX + 1);
    if (!client || !p || !result) {
        if (client) esp_http_client_cleanup(client);
        free(p);
        free(result);
        return false;
    }
    if (!sel_begin(p, &src->select, result, FP_DATA_BODY_MAX + 1)) {
        esp_http_client_cleanup(client);
        free(p);
        free(result);
        return false;
    }
    esp_http_client_set_header(client, "Accept", "application/json");
    if (src->token[0] && src->header[0]) {
        char hv[FP_DATA_TOKEN_MAX + FP_DATA_PREFIX_MAX];
        snprintf(hv, sizeof(hv), "%s%s", src->prefix, src->token);
        esp_http_client_set_header(client, src->header, hv);
    }
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "select data open: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        free(p);
        free(result);
        return false;
    }
    esp_http_client_fetch_headers(client);
    char chunk[768];
    int total = 0;
    bool parse_ok = true;
    for (;;) {
        int n = esp_http_client_read(client, chunk, sizeof(chunk));
        if (n < 0) { parse_ok = false; break; }
        if (n == 0) break;
        total += n;
        for (int i = 0; i < n && parse_ok; ++i)
            if (!sel_feed_char(p, chunk[i])) parse_ok = false;
        if (!parse_ok) break;
    }
    int status = esp_http_client_get_status_code(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    bool complete = parse_ok && p->sp == 0 && !p->in_str && p->matched > 0;
    if (status == 200 && total > 0 && complete &&
        sel_puts(p, "]}")) {
        result[p->pos] = '\0';
        *out = result;
        *out_len = p->pos;
        ESP_LOGI(TAG, "select stream: HTTP %d, %d bytes in, %d objects, %d bytes out",
                 status, total, p->matched, p->pos);
        free(p);
        return true;
    }
    ESP_LOGW(TAG, "select stream failed: HTTP %d, %d bytes, %d objects", status, total, p->matched);
    free(p);
    free(result);
    return false;
}

static void fp_data_task(void *arg)
{
    (void)arg;
    for (;;) {
        fp_data_src_t src;
        bool active = false;
        uint32_t gen = 0, attempted = 0;
        if (s_data_lock) {
            xSemaphoreTake(s_data_lock, portMAX_DELAY);
            src = s_data_src;
            active = s_data_src_active;
            gen = s_data_gen;
            attempted = s_data_attempted_ms;
            xSemaphoreGive(s_data_lock);
        }
        if (active && src.url[0] && wifi_is_connected()) {
            uint32_t now = fp_uptime_ms();
            bool due = attempted == 0 ||
                       (uint32_t)(now - attempted) >= (uint32_t)src.refresh_s * 1000u;
            if (due) {
                if (s_data_lock) {
                    xSemaphoreTake(s_data_lock, portMAX_DELAY);
                    if (gen == s_data_gen) s_data_attempted_ms = now;
                    xSemaphoreGive(s_data_lock);
                }
                char *body = NULL;
                int len = 0;
                bool ok = src.select.n_fields > 0
                          ? fp_data_http_get_select(&src, &body, &len)
                          : fp_data_http_get(&src, &body, &len);
                jsmntok_t *toks = NULL;
                int ntok = 0;
                if (ok) {
                    toks = malloc(sizeof(jsmntok_t) * FP_DATA_TOKENS);
                    if (!toks) ok = false;
                    else {
                        jsmn_parser p;
                        jsmn_init(&p);
                        ntok = jsmn_parse(&p, body, (size_t)len, toks, FP_DATA_TOKENS);
                        if (ntok < 1) ok = false;
                    }
                }
                if (ok) {
                    xSemaphoreTake(s_data_lock, portMAX_DELAY);
                    if (gen == s_data_gen) {
                        free(s_data_body);
                        free(s_data_toks);
                        s_data_body = body;
                        s_data_toks = toks;
                        s_data_ntok = ntok;
                        body = NULL;
                        toks = NULL;
                    }
                    xSemaphoreGive(s_data_lock);
                }
                free(body);
                free(toks);
                ESP_LOGI(TAG, "JSON data fetch: %s (%d bytes)",
                         ok ? "ok" : "failed", len);
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
}

void facepack_data_init(void)
{
    if (s_data_lock) return;
    s_data_lock = xSemaphoreCreateMutex();
    if (!s_data_lock) {
        ESP_LOGE(TAG, "failed to create JSON data mutex");
        return;
    }
    if (xTaskCreate(fp_data_task, "face_data", 8192, NULL, 3, &s_data_task) != pdPASS) {
        ESP_LOGE(TAG, "failed to create JSON data task");
        s_data_task = NULL;
    }
}

static void resolve_token(const char *name, char *out, size_t cap,
                          const struct tm *tm, bool valid,
                          const pomo_snapshot_t *snap, const char *row_path)
{
    out[0] = '\0';
    char tmp[48];
    if (strncmp(name, "x.", 2) == 0) {
        if (!appdata_get(name + 2, out, cap)) snprintf(out, cap, "--");
    } else if (strncmp(name, "json.", 5) == 0 || strncmp(name, "j.", 2) == 0) {
        const char *path = name[0] == 'j' && name[1] == '.' ? name + 2 : name + 5;
        if (!fp_json_get(path, out, cap)) snprintf(out, cap, "--");
    } else if (row_path && row_path[0] &&
               (strncmp(name, "r.", 2) == 0 || strncmp(name, "row.", 4) == 0)) {
        const char *sub = name[0] == 'r' && name[1] == '.' ? name + 2 : name + 4;
        char full[160];
        snprintf(full, sizeof(full), "%s.%s", row_path, sub);
        if (!fp_json_get(full, out, cap)) snprintf(out, cap, "--");
    } else if (strncmp(name, "r.", 2) == 0 || strncmp(name, "row.", 4) == 0) {
        snprintf(out, cap, "--");
    } else if (strcmp(name, "HH") == 0) {
        if (valid) snprintf(out, cap, "%02d", tm->tm_hour); else snprintf(out, cap, "--");
    } else if (strcmp(name, "H") == 0) {
        if (valid) snprintf(out, cap, "%d", tm->tm_hour); else snprintf(out, cap, "--");
    } else if (strcmp(name, "MM") == 0) {
        if (valid) snprintf(out, cap, "%02d", tm->tm_min); else snprintf(out, cap, "--");
    } else if (strcmp(name, "SS") == 0) {
        if (valid) snprintf(out, cap, "%02d", tm->tm_sec); else snprintf(out, cap, "--");
    } else if (strcmp(name, "DD") == 0) {
        if (valid) snprintf(out, cap, "%02d", tm->tm_mday); else snprintf(out, cap, "--");
    } else if (strcmp(name, "MO") == 0) {
        if (valid) snprintf(out, cap, "%02d", tm->tm_mon + 1); else snprintf(out, cap, "--");
    } else if (strcmp(name, "MON") == 0) {
        if (valid) {
            strftime(tmp, sizeof(tmp), "%b", tm);
            snprintf(out, cap, "%s", tmp);
        } else snprintf(out, cap, "--");
    } else if (strcmp(name, "WD") == 0) {
        if (valid) {
            strftime(tmp, sizeof(tmp), "%a", tm);
            snprintf(out, cap, "%s", tmp);
        } else snprintf(out, cap, "--");
    } else if (strcmp(name, "YYYY") == 0) {
        if (valid) snprintf(out, cap, "%04d", tm->tm_year + 1900); else snprintf(out, cap, "--");
    } else if (strcmp(name, "AMPM") == 0) {
        if (valid) snprintf(out, cap, "%s", tm->tm_hour < 12 ? "AM" : "PM"); else snprintf(out, cap, "--");
    } else if (strcmp(name, "TEMP") == 0 || strcmp(name, "TMIN") == 0 || strcmp(name, "TMAX") == 0) {
        weather_info_t wx;
        bool wok = g_settings.weather_on && weather_get(&wx) && wx.valid;
        if (wok) {
            float v = (name[1] == 'E') ? wx.temp_c : (name[1] == 'M' ? wx.tmax[0] : wx.tmin[0]);
            snprintf(out, cap, "%+d", (int)lroundf(weather_display_temp(v)));
        } else snprintf(out, cap, "--");
    } else if (strcmp(name, "UNIT") == 0) {
        snprintf(out, cap, "%s", g_settings.weather_units ? "F" : "C");
    } else if (strcmp(name, "HUM") == 0) {
        weather_info_t wx;
        if (g_settings.weather_on && weather_get(&wx) && wx.valid) snprintf(out, cap, "%d", wx.humidity);
        else snprintf(out, cap, "--");
    } else if (strcmp(name, "CITY") == 0) {
        snprintf(out, cap, "%s", g_settings.weather_city[0] ? g_settings.weather_city : "--");
    } else if (strcmp(name, "RAIN") == 0) {
        snprintf(out, cap, "%s",
                 (g_settings.weather_on && weather_rain_expected()) ? i18n_get(I18N_RAIN_SUFFIX) : "");
    } else if (strcmp(name, "WX") == 0) {
        weather_info_t wx;
        snprintf(out, cap, "%s", (g_settings.weather_on && weather_get(&wx) && wx.valid)
                 ? weather_describe(wx.code) : "--");
    } else if (strcmp(name, "IP") == 0) {
        if (!wifi_get_ip(tmp, sizeof(tmp))) snprintf(out, cap, "--");
        else snprintf(out, cap, "%s", tmp);
    } else if (strcmp(name, "SSID") == 0) {
        wifi_get_ssid(out, cap);
        if (out[0] == '\0') snprintf(out, cap, "--");
    } else if (strcmp(name, "FOCOS") == 0) {
        snprintf(out, cap, "%u", (unsigned)snap->today_count);
    } else if (strcmp(name, "META") == 0) {
        snprintf(out, cap, "%u", (unsigned)g_settings.daily_goal);
    } else if (strcmp(name, "STREAK") == 0) {
        snprintf(out, cap, "%d", fp_streak());
    } else if (strcmp(name, "BEST") == 0) {
        snprintf(out, cap, "%d", fp_streak());
    } else if (strcmp(name, "VER") == 0) {
        snprintf(out, cap, "%s", POMO_VERSION);
    }
}

static void expand_text(const char *src, char *out, size_t cap,
                        const struct tm *tm, bool valid, const pomo_snapshot_t *snap,
                        const char *row_path)
{
    size_t o = 0;
    out[0] = '\0';
    for (const char *p = src; *p && o + 1 < cap; ) {
        if (*p == '{') {
            const char *end = strchr(p + 1, '}');
            if (end && end - p - 1 < 56) {
                char name[56];
                size_t n = (size_t)(end - p - 1);
                memcpy(name, p + 1, n);
                name[n] = '\0';
                char val[64];
                resolve_token(name, val, sizeof(val), tm, valid, snap, row_path);
                append_str(out, cap, &o, val);
                p = end + 1;
                continue;
            }
        }
        out[o++] = *p++;
        out[o] = '\0';
    }
}

static void fp_fill_round_rect(int x, int y, int w, int h, int r, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int dy = 0; dy < h; ++dy) {
        int inset = 0;
        if (r > 0 && (dy < r || dy >= h - r)) {
            int d = (dy < r) ? (r - dy - 1) : (dy - (h - r));
            inset = r - (int)(sqrtf((float)(r * r - d * d)));
        }
        display_fill_rect(x + inset, y + dy, w - inset * 2, 1, color);
    }
}

static void fp_circle(int cx, int cy, int r, uint16_t color)
{
    for (int dy = -r; dy <= r; ++dy) {
        int k = r * r - dy * dy;
        if (k < 0) continue;
        int dx = (int)sqrtf((float)k);
        display_fill_rect(cx - dx, cy + dy, dx * 2 + 1, 1, color);
    }
}

static void fp_line(int x0, int y0, int x1, int y1, int size, uint16_t color)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int h = size > 0 ? size : 1;
    for (;;) {
        display_fill_rect(x0 - h / 2, y0 - h / 2, h, h, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static const fp_sprite_t *find_sprite(const facepack_t *p, const char *name)
{
    for (int i = 0; i < p->n_sprites; ++i) {
        if (strcmp(p->sprites[i].name, name) == 0) return &p->sprites[i];
    }
    return NULL;
}

static int ref_int(const char *ref, int fallback)
{
    if (!ref || !ref[0]) return fallback;
    char v[64];
    bool ok;
    if (strncmp(ref, "x.", 2) == 0) ok = appdata_get(ref + 2, v, sizeof(v));
    else if (strncmp(ref, "json.", 5) == 0) ok = fp_json_get(ref + 5, v, sizeof(v));
    else if (strncmp(ref, "j.", 2) == 0) ok = fp_json_get(ref + 2, v, sizeof(v));
    else return fallback;
    if (!ok || !v[0]) return fallback;
    return (int)atof(v);
}

static void fp_draw(const facepack_t *p, time_t now, bool valid, const struct tm *tm,
                    const pomo_snapshot_t *snap)
{
    for (int li = 0; li < p->n_layers; ++li) {
        const fp_layer_t *l = &p->layers[li];
        if (!fp_cond(l->when, now, tm, valid, snap)) continue;

        if (l->type == FP_RECT) {
            int r = l->r > 0 ? l->r : 0;
            if (l->has_stroke) {
                fp_fill_round_rect(l->x, l->y, l->w, l->h, r, l->stroke);
                fp_fill_round_rect(l->x + 2, l->y + 2, l->w - 4, l->h - 4,
                                   r > 2 ? r - 2 : 0, l->has_color ? l->color : p->bg);
            } else if (l->has_color) {
                fp_fill_round_rect(l->x, l->y, l->w, l->h, r, l->color);
            }
        } else if (l->type == FP_LINE) {
            fp_line(l->x, l->y, l->x2, l->y2, l->size, l->color);
        } else if (l->type == FP_CIRCLE) {
            if (l->has_stroke) {
                fp_circle(l->x, l->y, l->r, l->stroke);
                fp_circle(l->x, l->y, l->r - 2, l->has_color ? l->color : p->bg);
            } else if (l->has_color) {
                fp_circle(l->x, l->y, l->r, l->color);
            }
        } else if (l->type == FP_TEXT) {
            char expanded[160];
            expand_text(l->text, expanded, sizeof(expanded), tm, valid, snap, NULL);
            int scale = l->size ? l->size : 2;
            int tw = display_text_width_6x8(expanded, scale);
            int tx = l->x;
            if (l->align == 1) tx -= tw / 2;
            else if (l->align == 2) tx -= tw;
            display_draw_text_6x8(tx, l->y, expanded, scale, l->color);
        } else if (l->type == FP_TABLE) {
            int count = fp_json_array_count(l->path);
            int scale = l->size ? l->size : 2;
            int row_h = l->row_h ? l->row_h : 20;
            int max_rows = l->rows ? l->rows : 3;
            if (count <= 0) {
                char dash[4] = "--";
                int tw = display_text_width_6x8(dash, scale);
                int tx = l->x;
                if (l->align == 1) tx -= tw / 2;
                else if (l->align == 2) tx -= tw;
                display_draw_text_6x8(tx, l->y, dash, scale, l->color);
                continue;
            }
            for (int row = 0; row < max_rows && row < count; ++row) {
                char base[80];
                if (l->path[0])
                    snprintf(base, sizeof(base), "%s[%d]", l->path, row);
                else
                    snprintf(base, sizeof(base), "[%d]", row);
                char expanded[240];
                expand_text(l->text, expanded, sizeof(expanded), tm, valid, snap, base);
                int tw = display_text_width_6x8(expanded, scale);
                int tx = l->x;
                if (l->align == 1) tx -= tw / 2;
                else if (l->align == 2) tx -= tw;
                display_draw_text_6x8(tx, l->y + row * row_h, expanded, scale, l->color);
            }
        } else if (l->type == FP_SPRITE) {
            const fp_sprite_t *sp = find_sprite(p, l->sprite);
            if (!sp) continue;
            int scale = l->size ? l->size : 1;
            for (int sy = 0; sy < sp->h; ++sy) {
                for (int sx = 0; sx < sp->w; ++sx) {
                    uint8_t idx = sp->px[sy * FP_SPRITE_DIM + sx];
                    if (idx == 0 || idx > sp->pal_count) continue;
                    display_fill_rect(l->x + sx * scale, l->y + sy * scale,
                                      scale, scale, sp->pal[idx - 1]);
                }
            }
        } else if (l->type == FP_BAR) {
            int mx = 100;
            int val = l->value;
            if (l->value_ref[0]) {
                val = ref_int(l->value_ref, 0);
            } else if (l->value_var) {
                val = 0;
                if (l->value_var == 1) { val = valid ? tm->tm_sec : 0; mx = 60; }
                else if (l->value_var == 2) { val = valid ? tm->tm_min : 0; mx = 60; }
                else if (l->value_var == 3) { val = valid ? tm->tm_hour : 0; mx = 24; }
                else if (l->value_var == 4) {
                    val = (int)snap->today_count;
                    mx = g_settings.daily_goal ? g_settings.daily_goal : 1;
                } else if (l->value_var == 5) {
                    weather_info_t wx;
                    val = (g_settings.weather_on && weather_get(&wx) && wx.valid) ? wx.humidity : 0;
                    mx = 100;
                }
            }
            if (l->max_ref[0]) mx = ref_int(l->max_ref, mx);
            else if (l->max_set) mx = l->max;
            if (mx <= 0) mx = 100;
            if (val < 0) val = 0;
            if (val > mx) val = mx;
            int r = l->r > 0 ? l->r : 0;
            fp_fill_round_rect(l->x, l->y, l->w, l->h, r, l->track);
            int fill = (int)((long)l->w * val / mx);
            if (fill > 0) fp_fill_round_rect(l->x, l->y, fill, l->h, r, l->color);
        }
    }
}

bool facepack_is_builtin(const char *id)
{
    return id && (strcmp(id, "classic") == 0 || strcmp(id, "neon") == 0 ||
                  strcmp(id, "flip") == 0);
}

bool facepack_valid_id(const char *id)
{
    if (!id) return false;
    size_t n = strlen(id);
    if (n < 1 || n >= FACEPACK_MAX_ID || id[0] == '_') return false;
    for (size_t i = 0; i < n; ++i) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

static void fp_path(const char *id, char *path, size_t cap)
{
    snprintf(path, cap, "%s/%s.json", STORAGE_FACES_DIR, id);
}

static bool fp_read_file(const char *id, char **buf, size_t *len)
{
    char path[96];
    fp_path(id, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 1 || n >= FACEPACK_MAX_JSON) { fclose(f); return false; }
    char *b = malloc((size_t)n + 1);
    if (!b) { fclose(f); return false; }
    size_t got = fread(b, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(b); return false; }
    b[got] = '\0';
    *buf = b;
    *len = got;
    return true;
}

void facepack_sync(const char *id)
{
    if (!id) id = "";
    if (s_tried && strcmp(s_last_req, id) == 0) return;
    snprintf(s_last_req, sizeof(s_last_req), "%s", id);
    s_tried = true;
    s_active_ok = false;
    s_active.id[0] = '\0';
    if (facepack_is_builtin(id) || !facepack_valid_id(id)) {
        ESP_LOGI(TAG, "using built-in face '%s'", id);
        fp_data_update_source();
        return;
    }
    char *buf = NULL;
    size_t len = 0;
    if (!fp_read_file(id, &buf, &len)) {
        ESP_LOGW(TAG, "face '%s' is not installed", id);
        fp_data_update_source();
        return;
    }
    char err[96];
    if (fp_parse(buf, len, &s_active, err, sizeof(err))) {
        s_active_ok = true;
        ESP_LOGI(TAG, "loaded face '%s' (%u layers, %u sprites)", s_active.id,
                 (unsigned)s_active.n_layers, (unsigned)s_active.n_sprites);
    } else {
        ESP_LOGW(TAG, "face '%s' failed to load: %s", id, err);
        s_active.id[0] = '\0';
    }
    free(buf);
    fp_data_update_source();
}

void facepack_reload(void)
{
    s_tried = false;
    s_last_req[0] = '\0';
}

bool facepack_active(void) { return s_active_ok; }
const char *facepack_active_id(void) { return s_active.id; }
uint8_t facepack_active_kind(void) { return s_active_ok ? s_active.kind : FP_KIND_UNSET; }
uint16_t facepack_bg(void) { return s_active_ok ? s_active.bg : FP_BG; }
bool facepack_uses_external(void) { return s_active_ok && s_active.uses_external; }

const char *facepack_kind_name(uint8_t kind)
{
    if (kind == FACEPACK_KIND_APP) return "app";
    if (kind == FACEPACK_KIND_WEATHER) return "weather";
    return "clock";
}

void facepack_draw(void)
{
    if (!s_active_ok) return;
    time_t now = time(NULL);
    bool valid = now > (time_t)1700000000;
    struct tm tm;
    localtime_r(&now, &tm);
    pomo_snapshot_t snap;
    pomodoro_snapshot(&snap);
    fp_draw(&s_active, now, valid, &tm, &snap);
}

int facepack_list(facepack_entry_t *out, int max_items)
{
    if (!out || max_items <= 0) return 0;
    DIR *d = opendir(STORAGE_FACES_DIR);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < max_items) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".json") != 0) continue;
        char id[FACEPACK_MAX_ID];
        snprintf(id, sizeof(id), "%.*s", (int)(l - 5), e->d_name);
        if (!facepack_valid_id(id) || facepack_is_builtin(id)) continue;
        char *buf = NULL;
        size_t len = 0;
        if (!fp_read_file(id, &buf, &len)) continue;
        facepack_t *tmp = calloc(1, sizeof(*tmp));
        if (tmp) {
            char err[96];
            if (fp_parse(buf, len, tmp, err, sizeof(err))) {
                memset(&out[n], 0, sizeof(out[n]));
                snprintf(out[n].id, sizeof(out[n].id), "%s", tmp->id);
                snprintf(out[n].name, sizeof(out[n].name), "%s", tmp->name);
                out[n].kind = tmp->kind;
                out[n].miniapp = tmp->kind == FACEPACK_KIND_APP;
                n++;
            }
            free(tmp);
        }
        free(buf);
    }
    closedir(d);
    return n;
}

bool facepack_install_json(const char *json, size_t len, char *out_id, size_t idcap,
                           char *out_name, size_t namecap, bool *out_miniapp,
                           uint8_t *out_kind, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    facepack_t *tmp = calloc(1, sizeof(*tmp));
    if (!tmp) {
        seterr(err, errcap, "out of memory");
        return false;
    }
    if (!fp_parse(json, len, tmp, err, errcap)) {
        free(tmp);
        return false;
    }
    if (!facepack_valid_id(tmp->id) || facepack_is_builtin(tmp->id)) {
        free(tmp);
        seterr(err, errcap, "invalid or reserved package id");
        return false;
    }
    char path[96], tmpath[112];
    fp_path(tmp->id, path, sizeof(path));
    snprintf(tmpath, sizeof(tmpath), "%s.part", path);
    FILE *f = fopen(tmpath, "wb");
    if (!f) {
        free(tmp);
        seterr(err, errcap, "cannot create package file");
        return false;
    }
    size_t wr = fwrite(json, 1, len, f);
    int rc = fclose(f);
    if (wr != len || rc != 0) {
        remove(tmpath);
        free(tmp);
        seterr(err, errcap, "cannot write package file");
        return false;
    }
    if (rename(tmpath, path) != 0) {
        remove(path);
        if (rename(tmpath, path) != 0) {
            remove(tmpath);
            free(tmp);
            seterr(err, errcap, "cannot replace package file");
            return false;
        }
    }
    if (out_id && idcap) snprintf(out_id, idcap, "%s", tmp->id);
    if (out_name && namecap) snprintf(out_name, namecap, "%s", tmp->name);
    if (out_miniapp) *out_miniapp = tmp->kind == FACEPACK_KIND_APP;
    if (out_kind) *out_kind = tmp->kind;
    ESP_LOGI(TAG, "installed face '%s' (%u bytes)", tmp->id, (unsigned)len);
    free(tmp);
    return true;
}

bool facepack_delete(const char *id)
{
    if (!id || !facepack_valid_id(id) || facepack_is_builtin(id)) return false;
    char path[96];
    fp_path(id, path, sizeof(path));
    return remove(path) == 0;
}
