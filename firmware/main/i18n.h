#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Screen language order is also the /api/language numeric value. */
enum {
    I18N_EN = 0,
    I18N_RU,
    I18N_DE,
    I18N_FR,
    I18N_PT,
    I18N_ES,
    I18N_IT,
    I18N_LANG_COUNT
};

typedef enum {
    I18N_FOCUS_PREFIX = 0,
    I18N_SHORT_BREAK,
    I18N_LONG_BREAK,
    I18N_PAUSED,
    I18N_ENDS,
    I18N_TODAY,
    I18N_HIGH,
    I18N_LOW,
    I18N_WAIT_TIME,
    I18N_OTA_READY,
    I18N_CONNECTING,
    I18N_TAP_FOCUS_SETUP,
    I18N_TAP_PAUSE_SETUP,
    I18N_TAP_RESUME_SETUP,
    I18N_WIFI_SETUP,
    I18N_PASS,
    I18N_ACT_READ,
    I18N_ACT_STUDY,
    I18N_ACT_CODE,
    I18N_ACT_TASKS,
    I18N_ACT_DRAW,
    I18N_WX_CLEAR,
    I18N_WX_PARTLY,
    I18N_WX_CLOUDY,
    I18N_WX_FOG,
    I18N_WX_DRIZZLE,
    I18N_WX_RAIN,
    I18N_WX_SNOW,
    I18N_WX_THUNDER,
    I18N_WX_WEATHER,
    I18N_RAIN_SUFFIX,
    I18N_HUMIDITY,
    I18N_SCREEN_CLOCK,
    I18N_SCREEN_FOCUS,
    I18N_SCREEN_MINI,
    I18N_SCREEN_WEATHER,
    I18N_SCREEN_SETTINGS,
    I18N_READY,
    I18N_NO_MINI,
    I18N_SCREENS,
    I18N_HINT_CAROUSEL,
    I18N_COUNT
} i18n_id_t;

const char *i18n_get(i18n_id_t id);
const char *i18n_language_name(unsigned lang);

#ifdef __cplusplus
}
#endif
