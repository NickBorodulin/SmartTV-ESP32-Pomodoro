#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define THEME_ID_MAX 24
#define THEME_NAME_MAX 40
#define THEME_MAX_ZIP (512u * 1024u)
#define THEME_DIR "/storage/themes"
#define THEME_UPLOAD_PATH THEME_DIR "/_upload.zip"

typedef enum {
    THEME_COLOR_BG = 0,
    THEME_COLOR_TEXT,
    THEME_COLOR_MUTED,
    THEME_COLOR_ACCENT,
    THEME_COLOR_CARD,
    THEME_COLOR_LINE,
    THEME_COLOR_GREEN,
    THEME_COLOR_AMBER,
    THEME_COLOR_CYAN,
    THEME_COLOR_MAGENTA,
    THEME_COLOR_POMO_BG,
    THEME_COLOR_POMO_DIM,
    THEME_COLOR_POMO_MUTED,
    THEME_COLOR_POMO_TEXT,
    THEME_COLOR_POMO_SHORT,
    THEME_COLOR_POMO_LONG,
    THEME_COLOR_WX_BG,
    THEME_COLOR_WIN95_TEAL,
    THEME_COLOR_FLIP_BG,
    THEME_COLOR_FLIP_CARD,
    THEME_COLOR_FLIP_TEXT,
    THEME_COLOR_FLIP_MUTED,
    THEME_COLOR_FLIP_SHORT,
    THEME_COLOR_FLIP_TOP,
    THEME_COLOR_FLIP_BOTTOM,
    THEME_COLOR_FLIP_FG,
    THEME_COLOR_COUNT
} theme_color_id_t;

typedef enum {
    THEME_FONT_CLOCK = 0,
    THEME_FONT_DATE,
    THEME_FONT_TITLE,
    THEME_FONT_LABEL,
    THEME_FONT_VALUE,
    THEME_FONT_HINT,
    THEME_FONT_COUNT
} theme_font_role_t;

typedef struct {
    char id[THEME_ID_MAX];
    char name[THEME_NAME_MAX];
    bool active;
    uint32_t bytes;
} theme_entry_t;

/* Defaults, valid before LittleFS is mounted. */
void theme_init(void);

/* Create THEME_DIR if needed. Called after storage_init(). */
void theme_ensure_dir(void);

/* Re-read settings.theme_id from LittleFS and activate it (or fall back to
 * the built-in look). Returns true when no theme is active or it loaded. */
bool theme_reload(void);

/* Guarantee that an installed theme is active. If settings.theme_id is empty
 * or broken, choose an installed theme (win95 when present) and persist it. */
bool theme_ensure_active(void);

const char *theme_active_id(void);
const char *theme_active_name(void);
bool theme_is_active(void);

uint16_t theme_color(theme_color_id_t id);
uint8_t theme_font_size(theme_font_role_t role);
uint32_t theme_boot_ms(void);

/* Draw the theme's static 240x240 boot image in bands. Returns false when
 * there is no active theme image, so the caller can draw the old splash. */
bool theme_draw_boot_bmp(void);

/* Draw one themed carousel icon (screen index 0..4) at x/y with pixel scale.
 * Returns false when the active theme has no loaded icon for that screen. */
bool theme_draw_carousel_icon(int screen, int x, int y, int scale);

/* Installed user themes. Built-in/system look is represented by empty id. */
int theme_list(theme_entry_t *out, int max_items);

/* Install an already-uploaded ZIP (must contain STORE entries, no deflate).
 * On success the theme is installed but not activated. */
bool theme_install_zip(const char *zip_path, char *out_id, size_t idcap,
                       char *out_name, size_t namecap, char *err, size_t errcap);

/* Set theme_id (empty string => built-in look), save settings and reload. */
bool theme_apply(const char *id, char *err, size_t errcap);

bool theme_delete(const char *id, char *err, size_t errcap);

#ifdef __cplusplus
}
#endif
