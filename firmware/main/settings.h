#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t brightness;       /* daytime / base, 5..100 % */
    uint8_t work_min;         /* 1..99 */
    uint8_t short_min;        /* 1..60 */
    uint8_t long_min;         /* 1..99 */
    uint8_t long_every;       /* 0 = never a long break, else every N focuses */
    uint8_t auto_start;       /* 0/1 */
    uint8_t daily_goal;       /* 0 = no goal, else focuses per day */
    char face_id[24];         /* built-in ("classic"/"neon"/"flip") or JSON package id */
    uint8_t night_on;         /* 0/1 */
    uint16_t night_start;     /* minutes from local midnight, 0..1439 */
    uint16_t night_end;       /* exclusive */
    uint8_t night_brightness; /* 1..100 */
    uint8_t weather_on;       /* 0/1 */
    uint8_t activity;         /* focus activity: 0 read, 1 study, 2 code, 3 tasks, 4 draw */
    uint8_t language;         /* i18n.h I18N_EN..I18N_IT; default Russian */
    uint8_t weather_units;    /* 0 = Celsius, 1 = Fahrenheit */
    uint8_t weather_rain;     /* show a rain hint when forecast has rain */
    uint8_t hour12;           /* Flip uses a 12-hour clock */
    uint8_t focus_hide;       /* Flip's right pill shows humidity instead of focus */
    uint8_t boot_screen;      /* device screen shown after boot (0..4) */
    uint8_t screen_order[5];  /* carousel order, permutation of 0..4 */
    uint8_t screen_hidden;    /* bitmask: 1 = screen excluded from the carousel */
    char mini_order[192];     /* comma-separated miniapp ids; empty = default */
    int32_t weather_lat_e4;   /* latitude * 10000 */
    int32_t weather_lon_e4;   /* longitude * 10000 */
    char weather_city[40];    /* last selected/searched city */
    char weather_face_id[24]; /* JSON weather package id; empty = built-in */
    char theme_id[24];        /* installed device theme id; empty = built-in */
} pomo_settings_t;

extern pomo_settings_t g_settings;

/* Load settings from NVS ("pomo" namespace) with defaults + range checks. */
void settings_init(void);

/* Persist settings. Returns true on success. */
bool settings_save(void);

/* Fixed local-time night window. Returns false before SNTP and when off. */
bool settings_is_night(void);

/* Brightness that should currently be applied (night or base). */
int settings_effective_brightness(void);

#ifdef __cplusplus
}
#endif
