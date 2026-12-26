#include "theme.h"
#include "display.h"
#include "settings.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"
#include "jsmn.h"

static const char *TAG = "theme";

#define THEME_JSON_MAX 8192
#define THEME_MAX_TOKENS 512
#define THEME_ICON_W 32
#define THEME_ICON_H 32
#define THEME_ICON_COUNT 5
#define THEME_BOOT_W 240
#define THEME_BOOT_H 240

#define TRGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

typedef struct {
    char id[THEME_ID_MAX];
    char name[THEME_NAME_MAX];
    uint32_t boot_ms;
    uint16_t colors[THEME_COLOR_COUNT];
    uint8_t sizes[THEME_FONT_COUNT];
} theme_cfg_t;

typedef struct {
    FILE *f;
    int width;
    int height;
    int topdown;
    uint32_t stride;
    uint32_t data_offset;
} theme_bmp_t;

static uint16_t s_colors[THEME_COLOR_COUNT];
static uint8_t s_sizes[THEME_FONT_COUNT];
static uint32_t s_boot_ms = 5000;
static char s_active_id[THEME_ID_MAX];
static char s_active_name[THEME_NAME_MAX];
static bool s_active;

/* Loaded RGB565 icons + 1 = opaque, 0 = transparency-key.  They are only
 * allocated as BSS when a theme is active; the default UI uses the original
 * WIN95_* C arrays from win95_icons.h. */
static uint16_t s_icon_px[THEME_ICON_COUNT][THEME_ICON_W * THEME_ICON_H];
static uint8_t s_icon_mask[THEME_ICON_COUNT][(THEME_ICON_W * THEME_ICON_H + 7) / 8];
static bool s_icon_ok[THEME_ICON_COUNT];

static const char *const k_img_slots[THEME_ICON_COUNT + 1] = {
    "boot", "carousel.clock", "carousel.focus", "carousel.mini",
    "carousel.weather", "carousel.settings"
};
static const char *const k_img_paths[THEME_ICON_COUNT + 1] = {
    "boot.bmp", "icons/clock.bmp", "icons/focus.bmp", "icons/mini.bmp",
    "icons/weather.bmp", "icons/settings.bmp"
};

static const char *const k_color_keys[THEME_COLOR_COUNT] = {
    "bg", "text", "muted", "accent", "card", "line",
    "green", "amber", "cyan", "magenta", "pomo_bg", "pomo_dim",
    "pomo_muted", "pomo_text", "pomo_short", "pomo_long", "wx_bg",
    "win95_teal", "flip_bg", "flip_card", "flip_text", "flip_muted",
    "flip_short", "flip_top", "flip_bottom", "flip_fg"
};
static const char *const k_size_keys[THEME_FONT_COUNT] = {
    "clock", "date", "title", "label", "value", "hint"
};
static const uint8_t k_size_max[THEME_FONT_COUNT] = {5, 3, 3, 3, 8, 2};

static void cfg_defaults(theme_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->boot_ms = 5000;
    c->colors[THEME_COLOR_BG] = TRGB565(11, 15, 20);
    c->colors[THEME_COLOR_TEXT] = TRGB565(236, 231, 220);
    c->colors[THEME_COLOR_MUTED] = TRGB565(125, 143, 162);
    c->colors[THEME_COLOR_ACCENT] = TRGB565(255, 90, 71);
    c->colors[THEME_COLOR_CARD] = TRGB565(19, 28, 39);
    c->colors[THEME_COLOR_LINE] = TRGB565(38, 52, 66);
    c->colors[THEME_COLOR_GREEN] = TRGB565(90, 200, 137);
    c->colors[THEME_COLOR_AMBER] = TRGB565(255, 180, 100);
    c->colors[THEME_COLOR_CYAN] = TRGB565(0, 220, 255);
    c->colors[THEME_COLOR_MAGENTA] = TRGB565(255, 45, 155);
    c->colors[THEME_COLOR_POMO_BG] = TRGB565(0, 0, 0);
    c->colors[THEME_COLOR_POMO_DIM] = TRGB565(30, 30, 34);
    c->colors[THEME_COLOR_POMO_MUTED] = TRGB565(125, 125, 135);
    c->colors[THEME_COLOR_POMO_TEXT] = TRGB565(242, 242, 242);
    c->colors[THEME_COLOR_POMO_SHORT] = TRGB565(62, 207, 122);
    c->colors[THEME_COLOR_POMO_LONG] = TRGB565(79, 141, 255);
    c->colors[THEME_COLOR_WX_BG] = TRGB565(6, 16, 28);
    c->colors[THEME_COLOR_WIN95_TEAL] = TRGB565(0, 84, 84);
    c->colors[THEME_COLOR_FLIP_BG] = TRGB565(0, 0, 0);
    c->colors[THEME_COLOR_FLIP_CARD] = TRGB565(22, 22, 26);
    c->colors[THEME_COLOR_FLIP_TEXT] = TRGB565(242, 242, 242);
    c->colors[THEME_COLOR_FLIP_MUTED] = TRGB565(125, 125, 135);
    c->colors[THEME_COLOR_FLIP_SHORT] = TRGB565(62, 207, 122);
    c->colors[THEME_COLOR_FLIP_TOP] = TRGB565(46, 46, 52);
    c->colors[THEME_COLOR_FLIP_BOTTOM] = TRGB565(37, 37, 42);
    c->colors[THEME_COLOR_FLIP_FG] = TRGB565(244, 242, 234);
    c->sizes[THEME_FONT_CLOCK] = 5;
    c->sizes[THEME_FONT_DATE] = 2;
    c->sizes[THEME_FONT_TITLE] = 2;
    c->sizes[THEME_FONT_LABEL] = 2;
    c->sizes[THEME_FONT_VALUE] = 7;
    c->sizes[THEME_FONT_HINT] = 1;
}

static void apply_cfg(const theme_cfg_t *c)
{
    memcpy(s_colors, c->colors, sizeof(s_colors));
    memcpy(s_sizes, c->sizes, sizeof(s_sizes));
    s_boot_ms = c->boot_ms;
    snprintf(s_active_id, sizeof(s_active_id), "%s", c->id);
    snprintf(s_active_name, sizeof(s_active_name), "%s", c->name);
    s_active = true;
}

static void clear_active(void)
{
    s_active_id[0] = '\0';
    s_active_name[0] = '\0';
    s_active = false;
    s_boot_ms = 5000;
    for (int i = 0; i < THEME_ICON_COUNT; ++i) s_icon_ok[i] = false;
    theme_cfg_t c;
    cfg_defaults(&c);
    memcpy(s_colors, c.colors, sizeof(s_colors));
    memcpy(s_sizes, c.sizes, sizeof(s_sizes));
}

void theme_init(void)
{
    memset(s_icon_px, 0, sizeof(s_icon_px));
    memset(s_icon_mask, 0, sizeof(s_icon_mask));
    clear_active();
}

void theme_ensure_dir(void)
{
    mkdir(THEME_DIR, 0755);
}

const char *theme_active_id(void) { return s_active ? s_active_id : ""; }
const char *theme_active_name(void) { return s_active ? s_active_name : ""; }
bool theme_is_active(void) { return s_active; }
uint32_t theme_boot_ms(void) { return s_boot_ms; }

uint16_t theme_color(theme_color_id_t id)
{
    if (id < 0 || id >= THEME_COLOR_COUNT) return 0;
    return s_colors[id];
}

uint8_t theme_font_size(theme_font_role_t role)
{
    if (role < 0 || role >= THEME_FONT_COUNT) return 1;
    uint8_t v = s_sizes[role];
    if (v < 1) v = 1;
    if (v > k_size_max[role]) v = k_size_max[role];
    return v;
}

static bool theme_valid_id(const char *id)
{
    if (!id) return false;
    size_t n = strlen(id);
    if (n < 1 || n >= THEME_ID_MAX || id[0] == '_') return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) return false;
    }
    return true;
}

static void theme_dir_path(const char *id, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", THEME_DIR, id);
}

static void theme_file_path(const char *id, const char *rel, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s/%s", THEME_DIR, id, rel);
}

static bool read_small_file(const char *path, char **out, size_t *out_len, size_t max_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long n = ftell(f);
    if (n < 0 || (size_t)n > max_len) { fclose(f); return false; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return false; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return false; }
    buf[got] = '\0';
    *out = buf;
    *out_len = got;
    return true;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool theme_bmp_open(const char *path, int want_w, int want_h, theme_bmp_t *out,
                           char *err, size_t errcap)
{
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errcap, "cannot open %s", path);
        return false;
    }
    uint8_t h[54];
    if (fread(h, 1, sizeof(h), f) != sizeof(h) || h[0] != 'B' || h[1] != 'M') {
        snprintf(err, errcap, "%s: not a BMP file", path);
        fclose(f);
        return false;
    }
    const uint32_t data_offset = rd32(h + 10);
    const int width = (int)rd32(h + 18);
    const int raw_height = (int)rd32(h + 22);
    const int height = raw_height < 0 ? -raw_height : raw_height;
    const uint16_t bpp = rd16(h + 28);
    const uint32_t compression = rd32(h + 30);
    if (width != want_w || height != want_h || bpp != 24 || compression != 0 ||
        rd16(h + 26) != 1) {
        snprintf(err, errcap, "%s: expected %dx%d 24-bit uncompressed BMP",
                 path, want_w, want_h);
        fclose(f);
        return false;
    }
    const uint32_t stride = ((uint32_t)want_w * 3u + 3u) & ~3u;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    const long total = ftell(f);
    if (total < 0 || (uint32_t)total < data_offset + stride * (uint32_t)want_h) {
        snprintf(err, errcap, "%s: truncated BMP", path);
        fclose(f);
        return false;
    }
    out->f = f;
    out->width = width;
    out->height = height;
    out->topdown = raw_height < 0;
    out->stride = stride;
    out->data_offset = data_offset;
    return true;
}

static bool theme_bmp_row(theme_bmp_t *b, int y, uint8_t *row)
{
    const int src = b->topdown ? y : (b->height - 1 - y);
    const uint32_t off = b->data_offset + (uint32_t)src * b->stride;
    if (fseek(b->f, (long)off, SEEK_SET) != 0) return false;
    return fread(row, 1, (size_t)b->width * 3u, b->f) == (size_t)b->width * 3u;
}

static void theme_bmp_close(theme_bmp_t *b)
{
    if (b->f) fclose(b->f);
    b->f = NULL;
}

static void theme_remove_known(const char *dir_id)
{
    char path[128];
    for (int i = 0; i <= THEME_ICON_COUNT; ++i) {
        theme_file_path(dir_id, k_img_paths[i], path, sizeof(path));
        remove(path);
    }
    theme_file_path(dir_id, "icons", path, sizeof(path));
    rmdir(path);
    theme_file_path(dir_id, "theme.json", path, sizeof(path));
    remove(path);
    theme_dir_path(dir_id, path, sizeof(path));
    rmdir(path);
}

/* ---- theme.json ------------------------------------------------------- */

static int t_skip(const jsmntok_t *t, int i)
{
    int j = i + 1;
    if (t[i].type == JSMN_OBJECT) {
        for (int k = 0; k < t[i].size; ++k) {
            j = t_skip(t, j);
            j = t_skip(t, j);
        }
    } else if (t[i].type == JSMN_ARRAY) {
        for (int k = 0; k < t[i].size; ++k) j = t_skip(t, j);
    }
    return j;
}

static bool t_copy(const char *js, const jsmntok_t *t, char *out, size_t cap)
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

static bool t_eq(const char *js, const jsmntok_t *t, const char *want)
{
    const int n = (int)strlen(want);
    return t && t->type == JSMN_STRING && t->end - t->start == n &&
           memcmp(js + t->start, want, (size_t)n) == 0;
}

static int t_get(const char *js, const jsmntok_t *t, int obj, const char *key)
{
    if (obj < 0 || t[obj].type != JSMN_OBJECT) return -1;
    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        if (t[i].type == JSMN_STRING && t_eq(js, &t[i], key)) return i + 1;
        i = t_skip(t, i + 1);
    }
    return -1;
}

static bool t_int(const char *js, const jsmntok_t *t, int *out)
{
    char tmp[32];
    if (!t || t->type != JSMN_PRIMITIVE || !t_copy(js, t, tmp, sizeof(tmp))) return false;
    char *end = NULL;
    long v = strtol(tmp, &end, 10);
    if (end == tmp || !end || *end != '\0') return false;
    *out = (int)v;
    return true;
}

static bool parse_hex_color(const char *s, uint16_t *out)
{
    if (!s || strlen(s) != 7 || s[0] != '#') return false;
    char *end = NULL;
    unsigned long v = strtoul(s + 1, &end, 16);
    if (!end || *end != '\0') return false;
    *out = TRGB565((int)((v >> 16) & 0xFF), (int)((v >> 8) & 0xFF), (int)(v & 0xFF));
    return true;
}

static int color_index(const char *key)
{
    for (int i = 0; i < THEME_COLOR_COUNT; ++i)
        if (strcmp(key, k_color_keys[i]) == 0) return i;
    return -1;
}

static int size_index(const char *key)
{
    for (int i = 0; i < THEME_FONT_COUNT; ++i)
        if (strcmp(key, k_size_keys[i]) == 0) return i;
    return -1;
}

static void apply_base_color(theme_cfg_t *c, int idx, uint16_t v)
{
    if (idx == THEME_COLOR_BG) {
        c->colors[THEME_COLOR_BG] = v;
        c->colors[THEME_COLOR_WX_BG] = v;
        c->colors[THEME_COLOR_POMO_BG] = v;
    } else if (idx == THEME_COLOR_TEXT) {
        c->colors[THEME_COLOR_TEXT] = v;
        c->colors[THEME_COLOR_POMO_TEXT] = v;
    } else if (idx == THEME_COLOR_MUTED) {
        c->colors[THEME_COLOR_MUTED] = v;
        c->colors[THEME_COLOR_POMO_MUTED] = v;
    } else {
        c->colors[idx] = v;
    }
}

static bool parse_colors_value(const char *js, const jsmntok_t *t, int obj,
                               theme_cfg_t *c, bool optional, char *err, size_t errcap)
{
    if (obj < 0) return true;
    if (t[obj].type != JSMN_OBJECT) {
        snprintf(err, errcap, "colors must be an object");
        return false;
    }
    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        int key_tok = i;
        int val_tok = i + 1;
        char key[24];
        if (!t_copy(js, &t[key_tok], key, sizeof(key))) {
            snprintf(err, errcap, "bad colors key");
            return false;
        }
        int idx = color_index(key);
        if (idx >= 0) {
            char val[16];
            uint16_t color = 0;
            if (!t_copy(js, &t[val_tok], val, sizeof(val)) ||
                !parse_hex_color(val, &color)) {
                snprintf(err, errcap, "bad colour for '%s' (use #RRGGBB)", key);
                return false;
            }
            const bool base = idx <= THEME_COLOR_LINE;
            if ((base && !optional) || (!base && optional)) apply_base_color(c, idx, color);
        }
        i = t_skip(t, val_tok);
    }
    return true;
}

static bool parse_sizes_value(const char *js, const jsmntok_t *t, int obj,
                              theme_cfg_t *c, char *err, size_t errcap)
{
    if (obj < 0) return true;
    if (t[obj].type != JSMN_OBJECT) {
        snprintf(err, errcap, "font.sizes must be an object");
        return false;
    }
    int i = obj + 1;
    for (int k = 0; k < t[obj].size; ++k) {
        int key_tok = i;
        int val_tok = i + 1;
        char key[24];
        if (!t_copy(js, &t[key_tok], key, sizeof(key))) {
            snprintf(err, errcap, "bad font.sizes key");
            return false;
        }
        int idx = size_index(key);
        if (idx >= 0) {
            int v = 0;
            if (!t_int(js, &t[val_tok], &v) || v < 1 || v > 8) {
                snprintf(err, errcap, "bad size for '%s' (use 1..8)", key);
                return false;
            }
            c->sizes[idx] = (uint8_t)v;
        }
        i = t_skip(t, val_tok);
    }
    return true;
}

static bool parse_manifest(const char *js, size_t len, theme_cfg_t *out,
                           char *err, size_t errcap)
{
    jsmntok_t *t = (jsmntok_t *)calloc(THEME_MAX_TOKENS, sizeof(*t));
    if (!t) {
        snprintf(err, errcap, "out of memory");
        return false;
    }
    jsmn_parser p;
    jsmn_init(&p);
    int n = jsmn_parse(&p, js, len, t, THEME_MAX_TOKENS);
    bool ok = n > 0 && t[0].type == JSMN_OBJECT;
    if (!ok) {
        snprintf(err, errcap, "theme.json is not a valid JSON object");
        free(t);
        return false;
    }

    theme_cfg_t c;
    cfg_defaults(&c);
    int v = t_get(js, t, 0, "format");
    int fmt = 0;
    if (v < 0 || !t_int(js, &t[v], &fmt) || fmt != 1) {
        snprintf(err, errcap, "theme.json: format must be 1");
        ok = false;
    }
    if (ok) {
        v = t_get(js, t, 0, "id");
        if (v < 0 || !t_copy(js, &t[v], c.id, sizeof(c.id)) || !theme_valid_id(c.id)) {
            snprintf(err, errcap, "theme.json: invalid id");
            ok = false;
        }
    }
    if (ok) {
        v = t_get(js, t, 0, "name");
        if (v < 0 || !t_copy(js, &t[v], c.name, sizeof(c.name)) || !c.name[0]) {
            snprintf(err, errcap, "theme.json: missing name");
            ok = false;
        }
    }
    if (ok) {
        v = t_get(js, t, 0, "boot_ms");
        if (v >= 0) {
            int ms = 0;
            if (!t_int(js, &t[v], &ms) || ms < 1000 || ms > 10000) {
                snprintf(err, errcap, "theme.json: boot_ms must be 1000..10000");
                ok = false;
            } else {
                c.boot_ms = (uint32_t)ms;
            }
        }
    }
    if (ok) {
        int colors = t_get(js, t, 0, "colors");
        ok = parse_colors_value(js, t, colors, &c, false, err, errcap) &&
             parse_colors_value(js, t, colors, &c, true, err, errcap);
    }
    if (ok) {
        int font = t_get(js, t, 0, "font");
        if (font >= 0) {
            if (t[font].type != JSMN_OBJECT) {
                snprintf(err, errcap, "font must be an object");
                ok = false;
            } else {
                int sizes = t_get(js, t, font, "sizes");
                ok = parse_sizes_value(js, t, sizes, &c, err, errcap);
            }
        }
    }
    if (ok) {
        int images = t_get(js, t, 0, "images");
        if (images < 0 || t[images].type != JSMN_OBJECT ||
            t[images].size != THEME_ICON_COUNT + 1) {
            snprintf(err, errcap, "theme.json: images must contain exactly six required slots");
            ok = false;
        } else {
            for (int i = 0; i <= THEME_ICON_COUNT; ++i) {
                int a = t_get(js, t, images, k_img_slots[i]);
                if (a < 0 || !t_eq(js, &t[a], k_img_paths[i])) {
                    snprintf(err, errcap, "theme.json: bad image path for '%s'", k_img_slots[i]);
                    ok = false;
                    break;
                }
            }
        }
    }
    free(t);
    if (!ok) return false;
    *out = c;
    return true;
}

static bool theme_load_cfg(const char *id, theme_cfg_t *cfg, char *err, size_t errcap)
{
    char path[128];
    theme_file_path(id, "theme.json", path, sizeof(path));
    char *js = NULL;
    size_t len = 0;
    if (!read_small_file(path, &js, &len, THEME_JSON_MAX)) {
        snprintf(err, errcap, "theme.json is missing or too large");
        return false;
    }
    bool ok = parse_manifest(js, len, cfg, err, errcap);
    free(js);
    if (!ok) return false;
    if (strcmp(cfg->id, id) != 0) {
        snprintf(err, errcap, "theme id does not match its folder");
        return false;
    }
    return true;
}

static bool theme_check_files(const char *id, char *err, size_t errcap)
{
    char path[128];
    for (int i = 0; i <= THEME_ICON_COUNT; ++i) {
        theme_file_path(id, k_img_paths[i], path, sizeof(path));
        theme_bmp_t b;
        const int w = i == 0 ? THEME_BOOT_W : THEME_ICON_W;
        const int h = i == 0 ? THEME_BOOT_H : THEME_ICON_H;
        if (!theme_bmp_open(path, w, h, &b, err, errcap)) return false;
        theme_bmp_close(&b);
    }
    return true;
}

/* Prefer the Windows 95 theme as the factory default, otherwise take the
 * first installed theme. No theme is compiled into the UI as a special row. */
static bool theme_pick_installed(char *out, size_t cap)
{
    theme_entry_t list[8];
    const int n = theme_list(list, 8);
    if (n <= 0) return false;
    const char *pick = list[0].id;
    for (int i = 0; i < n; ++i) {
        if (strcmp(list[i].id, "win95") == 0) { pick = list[i].id; break; }
    }
    snprintf(out, cap, "%s", pick);
    return true;
}

/* ---- icons and boot image ------------------------------------------- */

static bool theme_load_icon(int idx)
{
    char path[128];
    theme_file_path(s_active_id, k_img_paths[idx + 1], path, sizeof(path));
    char err[96];
    theme_bmp_t b;
    if (!theme_bmp_open(path, THEME_ICON_W, THEME_ICON_H, &b, err, sizeof(err))) {
        ESP_LOGW(TAG, "theme icon: %s", err);
        return false;
    }
    memset(s_icon_px[idx], 0, sizeof(s_icon_px[idx]));
    memset(s_icon_mask[idx], 0, sizeof(s_icon_mask[idx]));
    uint8_t row[THEME_ICON_W * 3];
    bool ok = true;
    for (int y = 0; y < THEME_ICON_H && ok; ++y) {
        ok = theme_bmp_row(&b, y, row);
        if (!ok) break;
        for (int x = 0; x < THEME_ICON_W; ++x) {
            const uint8_t bb = row[x * 3];
            const uint8_t gg = row[x * 3 + 1];
            const uint8_t rr = row[x * 3 + 2];
            if (rr == 255 && gg == 0 && bb == 255) continue; /* key */
            const int p = y * THEME_ICON_W + x;
            s_icon_px[idx][p] = TRGB565(rr, gg, bb);
            s_icon_mask[idx][p >> 3] |= (uint8_t)(1u << (p & 7));
        }
    }
    theme_bmp_close(&b);
    return ok;
}

static bool theme_load_icons(void)
{
    bool all = true;
    for (int i = 0; i < THEME_ICON_COUNT; ++i) {
        s_icon_ok[i] = theme_load_icon(i);
        if (!s_icon_ok[i]) all = false;
    }
    return all;
}

bool theme_draw_carousel_icon(int screen, int x, int y, int scale)
{
    if (!s_active || screen < 0 || screen >= THEME_ICON_COUNT ||
        !s_icon_ok[screen] || scale < 1) return false;
    for (int sy = 0; sy < THEME_ICON_H; ++sy) {
        for (int sx = 0; sx < THEME_ICON_W; ++sx) {
            const int p = sy * THEME_ICON_W + sx;
            if (!(s_icon_mask[screen][p >> 3] & (1u << (p & 7)))) continue;
            display_fill_rect(x + sx * scale, y + sy * scale, scale, scale,
                              s_icon_px[screen][p]);
        }
    }
    return true;
}

bool theme_draw_boot_bmp(void)
{
    if (!s_active) return false;
    char path[128];
    theme_file_path(s_active_id, k_img_paths[0], path, sizeof(path));
    char err[96];
    theme_bmp_t b;
    if (!theme_bmp_open(path, THEME_BOOT_W, THEME_BOOT_H, &b, err, sizeof(err))) {
        ESP_LOGW(TAG, "theme boot: %s", err);
        return false;
    }
    uint8_t row[THEME_BOOT_W * 3];
    bool ok = true;
    for (int band = 0; band < THEME_BOOT_H && ok; band += DISPLAY_BAND_HEIGHT) {
        display_begin_band(band);
        for (int yy = 0; yy < DISPLAY_BAND_HEIGHT && ok; ++yy) {
            const int y = band + yy;
            if (y >= THEME_BOOT_H) break;
            ok = theme_bmp_row(&b, y, row);
            if (!ok) break;
            int x = 0;
            while (x < THEME_BOOT_W) {
                const uint8_t bb = row[x * 3];
                const uint8_t gg = row[x * 3 + 1];
                const uint8_t rr = row[x * 3 + 2];
                const uint16_t color = TRGB565(rr, gg, bb);
                int x2 = x + 1;
                while (x2 < THEME_BOOT_W) {
                    const uint16_t c2 = TRGB565(row[x2 * 3 + 2], row[x2 * 3 + 1],
                                                row[x2 * 3]);
                    if (c2 != color) break;
                    ++x2;
                }
                display_fill_rect(x, y, x2 - x, 1, color);
                x = x2;
            }
        }
        if (ok) display_flush();
    }
    theme_bmp_close(&b);
    return ok;
}

/* ---- active theme ----------------------------------------------------- */

bool theme_reload(void)
{
    clear_active();
    const char *id = g_settings.theme_id;
    if (!id[0]) return true;

    theme_cfg_t cfg;
    char err[96];
    if (!theme_valid_id(id) || !theme_load_cfg(id, &cfg, err, sizeof(err))) {
        ESP_LOGW(TAG, "active theme '%s' not loaded: %s", id,
                 err[0] ? err : "invalid id");
        g_settings.theme_id[0] = '\0';
        return false;
    }
    apply_cfg(&cfg);
    if (!theme_check_files(id, err, sizeof(err))) {
        ESP_LOGW(TAG, "theme '%s': %s", id, err);
        clear_active();
        g_settings.theme_id[0] = '\0';
        return false;
    }
    if (!theme_load_icons()) {
        ESP_LOGW(TAG, "theme '%s': some icons failed to load", id);
    }
    ESP_LOGI(TAG, "theme '%s' loaded: boot_ms=%u, icons=%d", id,
             (unsigned)s_boot_ms, (int)s_active);
    return true;
}

bool theme_ensure_active(void)
{
    if (g_settings.theme_id[0] && theme_reload()) return true;
    char pick[THEME_ID_MAX];
    if (!theme_pick_installed(pick, sizeof(pick))) return false;
    snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", pick);
    settings_save();
    return theme_reload();
}

static uint32_t file_size_or_zero(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && st.st_size > 0 ? (uint32_t)st.st_size : 0;
}

int theme_list(theme_entry_t *out, int max_items)
{
    if (!out || max_items <= 0) return 0;
    theme_ensure_dir();
    DIR *d = opendir(THEME_DIR);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < max_items) {
        if (!theme_valid_id(e->d_name)) continue;
        theme_cfg_t cfg;
        char err[96];
        if (!theme_load_cfg(e->d_name, &cfg, err, sizeof(err))) continue;
        memset(&out[n], 0, sizeof(out[n]));
        snprintf(out[n].id, sizeof(out[n].id), "%s", cfg.id);
        snprintf(out[n].name, sizeof(out[n].name), "%s", cfg.name);
        out[n].active = s_active && strcmp(s_active_id, cfg.id) == 0;
        char path[128];
        theme_file_path(cfg.id, "theme.json", path, sizeof(path));
        out[n].bytes = file_size_or_zero(path);
        for (int i = 0; i <= THEME_ICON_COUNT; ++i) {
            theme_file_path(cfg.id, k_img_paths[i], path, sizeof(path));
            out[n].bytes += file_size_or_zero(path);
        }
        ++n;
    }
    closedir(d);
    for (int i = 1; i < n; ++i) {
        theme_entry_t v = out[i];
        int j = i - 1;
        while (j >= 0 && strcmp(out[j].id, v.id) > 0) {
            out[j + 1] = out[j];
            --j;
        }
        out[j + 1] = v;
    }
    return n;
}

/* ---- ZIP install (STORE only) ---------------------------------------- */

static const char *slot_name_to_path(const char *name)
{
    for (int i = 0; i <= THEME_ICON_COUNT; ++i)
        if (strcmp(name, k_img_paths[i]) == 0) return name;
    if (strcmp(name, "theme.json") == 0) return "theme.json";
    return NULL;
}

static bool zip_copy_entry(FILE *zf, const char *dest, uint32_t size)
{
    FILE *f = fopen(dest, "wb");
    if (!f) return false;
    uint8_t buf[512];
    uint32_t left = size;
    bool ok = true;
    while (left > 0) {
        const size_t want = left < sizeof(buf) ? left : sizeof(buf);
        const size_t got = fread(buf, 1, want, zf);
        if (got != want || fwrite(buf, 1, got, f) != got) { ok = false; break; }
        left -= (uint32_t)got;
    }
    if (fclose(f) != 0) ok = false;
    return ok;
}

bool theme_install_zip(const char *zip_path, char *out_id, size_t idcap,
                       char *out_name, size_t namecap, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!zip_path) {
        snprintf(err, errcap, "missing zip path");
        return false;
    }
    theme_ensure_dir();
    theme_remove_known(".tmp");
    char tmpdir[128];
    theme_dir_path(".tmp", tmpdir, sizeof(tmpdir));
    if (mkdir(tmpdir, 0755) != 0) {
        snprintf(err, errcap, "cannot create theme temp directory");
        return false;
    }
    char iconsdir[160];
    theme_file_path(".tmp", "icons", iconsdir, sizeof(iconsdir));
    if (mkdir(iconsdir, 0755) != 0) {
        theme_remove_known(".tmp");
        snprintf(err, errcap, "cannot create theme icons directory");
        return false;
    }

    FILE *zf = fopen(zip_path, "rb");
    if (!zf) {
        theme_remove_known(".tmp");
        snprintf(err, errcap, "cannot open uploaded ZIP");
        return false;
    }

    bool ok = true;
    uint32_t seen = 0;
    char *manifest = NULL;
    size_t manifest_len = 0;
    while (ok) {
        uint8_t h[30];
        const long here = ftell(zf);
        if (fread(h, 1, sizeof(h), zf) != sizeof(h)) break;
        const uint32_t sig = rd32(h);
        if (sig != 0x04034b50u) break; /* central directory */
        const uint16_t flags = rd16(h + 6);
        const uint16_t method = rd16(h + 8);
        const uint32_t csize = rd32(h + 18);
        const uint32_t usize = rd32(h + 22);
        const uint16_t nlen = rd16(h + 26);
        const uint16_t xlen = rd16(h + 28);
        if ((flags & 0x0008u) != 0 || method != 0 || csize != usize ||
            nlen == 0 || nlen >= 64 || usize > THEME_MAX_ZIP) {
            snprintf(err, errcap, "ZIP must use STORE (no compression/data descriptors)");
            ok = false;
            break;
        }
        char name[64];
        if (fread(name, 1, nlen, zf) != nlen) { ok = false; break; }
        name[nlen] = '\0';
        if (fseek(zf, xlen, SEEK_CUR) != 0) { ok = false; break; }
        const char *rel = slot_name_to_path(name);
        if (!rel) {
            snprintf(err, errcap, "unknown ZIP entry: %s", name);
            ok = false;
            break;
        }
        int bit = -1;
        if (strcmp(name, "theme.json") == 0) bit = 0;
        else {
            for (int i = 0; i <= THEME_ICON_COUNT; ++i)
                if (strcmp(name, k_img_paths[i]) == 0) bit = i + 1;
        }
        if (bit < 0 || (seen & (1u << bit))) {
            snprintf(err, errcap, "duplicate or invalid ZIP entry");
            ok = false;
            break;
        }
        seen |= 1u << bit;
        if (bit == 0) {
            if (usize > THEME_JSON_MAX || usize == 0) {
                snprintf(err, errcap, "theme.json is too large");
                ok = false;
                break;
            }
            manifest = (char *)malloc(usize + 1);
            if (!manifest || fread(manifest, 1, usize, zf) != usize) {
                snprintf(err, errcap, "out of memory or truncated theme.json");
                ok = false;
                break;
            }
            manifest[usize] = '\0';
            manifest_len = usize;
            char manifest_dest[192];
            theme_file_path(".tmp", "theme.json", manifest_dest, sizeof(manifest_dest));
            FILE *mf = fopen(manifest_dest, "wb");
            bool wrote = mf && fwrite(manifest, 1, usize, mf) == usize;
            if (mf && fclose(mf) != 0) wrote = false;
            if (!wrote) {
                snprintf(err, errcap, "could not extract theme.json");
                ok = false;
                break;
            }
        } else {
            char dest[192];
            theme_file_path(".tmp", k_img_paths[bit - 1], dest, sizeof(dest));
            if (!zip_copy_entry(zf, dest, usize)) {
                snprintf(err, errcap, "could not extract %s", name);
                ok = false;
                break;
            }
        }
        (void)here;
    }
    fclose(zf);

    if (ok && seen != ((1u << (THEME_ICON_COUNT + 2)) - 1u)) {
        snprintf(err, errcap, "ZIP is missing required theme files");
        ok = false;
    }
    theme_cfg_t cfg;
    if (ok) {
        char perr[96] = "";
        ok = manifest && parse_manifest(manifest, manifest_len, &cfg, perr, sizeof(perr));
        if (!ok) snprintf(err, errcap, "%s", perr[0] ? perr : "invalid theme.json");
    }
    free(manifest);
    if (ok) {
        char ferr[96] = "";
        ok = theme_check_files(".tmp", ferr, sizeof(ferr));
        if (!ok) snprintf(err, errcap, "%s", ferr);
    }
    if (!ok) {
        theme_remove_known(".tmp");
        return false;
    }

    theme_remove_known(cfg.id);
    char finaldir[128];
    theme_dir_path(cfg.id, finaldir, sizeof(finaldir));
    if (rename(tmpdir, finaldir) != 0) {
        snprintf(err, errcap, "cannot install theme directory");
        theme_remove_known(".tmp");
        return false;
    }
    if (out_id && idcap) snprintf(out_id, idcap, "%s", cfg.id);
    if (out_name && namecap) snprintf(out_name, namecap, "%s", cfg.name);
    ESP_LOGI(TAG, "installed theme '%s'", cfg.id);
    /* Re-read only if this id is the active one (reinstall/update). */
    if (strcmp(g_settings.theme_id, cfg.id) == 0) theme_reload();
    return true;
}

bool theme_apply(const char *id, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!id || !theme_valid_id(id)) {
        snprintf(err, errcap, "invalid theme id");
        return false;
    }
    theme_cfg_t cfg;
    if (!theme_load_cfg(id, &cfg, err, errcap)) return false;
    char ferr[96];
    if (!theme_check_files(id, ferr, sizeof(ferr))) {
        snprintf(err, errcap, "%s", ferr);
        return false;
    }
    char old[THEME_ID_MAX];
    snprintf(old, sizeof(old), "%s", g_settings.theme_id);
    snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", id);
    if (!theme_reload()) {
        snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", old);
        theme_reload();
        snprintf(err, errcap, "theme failed to load");
        return false;
    }
    if (!settings_save()) {
        snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", old);
        theme_reload();
        snprintf(err, errcap, "could not save active theme");
        return false;
    }
    return true;
}

bool theme_delete(const char *id, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!id || !theme_valid_id(id)) {
        snprintf(err, errcap, "invalid theme id");
        return false;
    }
    theme_entry_t list[8];
    if (theme_list(list, 8) <= 1) {
        snprintf(err, errcap, "cannot delete the last installed theme");
        return false;
    }
    char dir[128];
    theme_dir_path(id, dir, sizeof(dir));
    struct stat st;
    if (stat(dir, &st) != 0) {
        snprintf(err, errcap, "theme is not installed");
        return false;
    }
    const bool was_active = strcmp(g_settings.theme_id, id) == 0;
    theme_remove_known(id);
    if (was_active) {
        char pick[THEME_ID_MAX];
        if (theme_pick_installed(pick, sizeof(pick))) {
            snprintf(g_settings.theme_id, sizeof(g_settings.theme_id), "%s", pick);
            settings_save();
            theme_reload();
        }
    }
    return true;
}
