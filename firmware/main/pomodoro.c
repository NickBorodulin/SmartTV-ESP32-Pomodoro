#include "pomodoro.h"
#include "settings.h"
#include "board.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

static const char *TAG = "pomodoro";

#define POMO_STATS_MAGIC 0x504F4D53u /* "POMS" */
#define POMO_STATS_DAYS  7

typedef struct {
    uint32_t magic;
    uint32_t day_code[POMO_STATS_DAYS];
    uint16_t day_count[POMO_STATS_DAYS];
    uint32_t total_sessions;
    uint32_t total_minutes;
} pomo_stats_t;

/* A running session survives esp_restart / OTA. RTC_NOINIT is retained
 * across a software restart, but (without a battery) not across power loss;
 * settings and statistics live in NVS regardless. */
#define POMO_PERSIST_MAGIC   0x504D5254u /* "PMRT" */
#define POMO_PERSIST_VERSION 1

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint8_t phase;
    uint8_t cycle_done;
    uint8_t running;
    uint8_t reserved[3];
    uint32_t total_ms;
    uint32_t remaining_ms;
} pomo_persist_t;

RTC_NOINIT_ATTR static pomo_persist_t s_persist;

static pomo_stats_t s_stats;
static SemaphoreHandle_t s_lock;

static pomo_phase_t s_phase;
static bool s_running;
static uint32_t s_total_ms;
static uint32_t s_remaining_ms;
static uint32_t s_last_tick_ms;
static uint8_t s_cycle_done;
static uint32_t s_celebrate_until;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool local_day_code(uint32_t *out)
{
    time_t now = time(NULL);
    if (now < (time_t)1700000000) {
        *out = 0;
        return false;
    }
    struct tm tm;
    localtime_r(&now, &tm);
    *out = (uint32_t)(tm.tm_year + 1900) * 10000u +
           (uint32_t)(tm.tm_mon + 1) * 100u + (uint32_t)tm.tm_mday;
    return true;
}

static uint16_t stats_count_for_day(uint32_t code)
{
    if (code == 0) return 0;
    for (int i = 0; i < POMO_STATS_DAYS; ++i) {
        if (s_stats.day_code[i] == code) return s_stats.day_count[i];
    }
    return 0;
}

static void stats_defaults(void)
{
    memset(&s_stats, 0, sizeof(s_stats));
    s_stats.magic = POMO_STATS_MAGIC;
}

static void stats_load(void)
{
    stats_defaults();
    nvs_handle_t h;
    if (nvs_open(POMO_NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = sizeof(s_stats);
    pomo_stats_t tmp;
    esp_err_t err = nvs_get_blob(h, "stats", &tmp, &len);
    nvs_close(h);
    if (err == ESP_OK && len == sizeof(s_stats) && tmp.magic == POMO_STATS_MAGIC) {
        s_stats = tmp;
    } else {
        ESP_LOGI(TAG, "no saved statistics yet");
    }
}

static void stats_save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(POMO_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stats nvs_open: %s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_blob(h, "stats", &s_stats, sizeof(s_stats));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stats save: %s", esp_err_to_name(err));
    }
}

static void stats_add_focus(void)
{
    uint32_t code = 0;
    local_day_code(&code);
    if (code == 0) {
        /* Wall clock is not valid yet (before SNTP): keep the all-time
         * totals but do not pollute the daily history with a fake day. */
        s_stats.total_sessions++;
        s_stats.total_minutes += g_settings.work_min;
        stats_save();
        return;
    }

    int slot = -1;
    for (int i = 0; i < POMO_STATS_DAYS; ++i) {
        if (s_stats.day_code[i] == code) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        /* Replace the oldest day, or the first empty slot. */
        slot = 0;
        for (int i = 0; i < POMO_STATS_DAYS; ++i) {
            if (s_stats.day_code[i] == 0) {
                slot = i;
                break;
            }
            if (s_stats.day_code[i] < s_stats.day_code[slot]) {
                slot = i;
            }
        }
        s_stats.day_code[slot] = code;
        s_stats.day_count[slot] = 0;
    }
    if (s_stats.day_count[slot] < 65535) {
        s_stats.day_count[slot]++;
    }
    s_stats.total_sessions++;
    s_stats.total_minutes += g_settings.work_min;
    stats_save();
}

static uint32_t phase_duration_ms(pomo_phase_t phase)
{
    uint8_t minutes = g_settings.work_min;
    if (phase == POMO_PHASE_SHORT) minutes = g_settings.short_min;
    else if (phase == POMO_PHASE_LONG) minutes = g_settings.long_min;
    if (minutes == 0) minutes = 1;
    return (uint32_t)minutes * 60000u;
}

static void start_phase_locked(pomo_phase_t phase, bool run)
{
    s_phase = phase;
    s_total_ms = phase_duration_ms(phase);
    s_remaining_ms = s_total_ms;
    s_running = run;
    s_last_tick_ms = now_ms();
}

/* Must be called with the mutex held. */
static void persist_locked(void)
{
    s_persist.magic = POMO_PERSIST_MAGIC;
    s_persist.version = POMO_PERSIST_VERSION;
    s_persist.phase = (uint8_t)s_phase;
    s_persist.cycle_done = s_cycle_done;
    s_persist.running = s_running ? 1 : 0;
    s_persist.total_ms = s_total_ms;
    s_persist.remaining_ms = s_remaining_ms;
    s_persist.reserved[0] = s_persist.reserved[1] = s_persist.reserved[2] = 0;
}

/* Must be called with the mutex held. */
static void advance_locked(bool completed)
{
    if (s_phase == POMO_PHASE_WORK) {
        bool long_next = false;
        if (completed) {
            if (s_cycle_done < 255) s_cycle_done++;
            stats_add_focus();
            long_next = g_settings.long_every != 0 &&
                        (s_cycle_done % g_settings.long_every) == 0;
        }
        start_phase_locked(long_next ? POMO_PHASE_LONG : POMO_PHASE_SHORT,
                           g_settings.auto_start != 0);
    } else if (s_phase == POMO_PHASE_SHORT) {
        start_phase_locked(POMO_PHASE_WORK, g_settings.auto_start != 0);
    } else if (s_phase == POMO_PHASE_LONG) {
        /* Original behaviour: a long break closes the cycle and returns to
         * the work phase (as a paused work phase when auto-start is off). */
        s_cycle_done = 0;
        start_phase_locked(POMO_PHASE_WORK, g_settings.auto_start != 0);
    }
}

/* Must be called with the mutex held. */
static void tick_locked(void)
{
    if (s_phase == POMO_PHASE_IDLE || !s_running) {
        return;
    }
    uint32_t now = now_ms();
    uint32_t dt = now - s_last_tick_ms;
    s_last_tick_ms = now;
    if (dt >= s_remaining_ms) {
        s_remaining_ms = 0;
        advance_locked(true);
        s_celebrate_until = now + 4000;
    } else {
        s_remaining_ms -= dt;
    }
    persist_locked();
}

void pomodoro_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        ESP_LOGE(TAG, "failed to create mutex");
    }
    s_phase = POMO_PHASE_IDLE;
    s_running = false;
    s_total_ms = 0;
    s_remaining_ms = 0;
    s_last_tick_ms = now_ms();
    s_cycle_done = 0;
    stats_load();

    /* Restore a focus/break that was running before the restart/OTA. */
    if (s_persist.magic == POMO_PERSIST_MAGIC &&
        s_persist.version == POMO_PERSIST_VERSION &&
        s_persist.phase >= POMO_PHASE_WORK && s_persist.phase <= POMO_PHASE_LONG &&
        s_persist.total_ms > 0 && s_persist.total_ms <= 100u * 60u * 1000u &&
        s_persist.remaining_ms <= s_persist.total_ms) {
        s_phase = (pomo_phase_t)s_persist.phase;
        s_cycle_done = s_persist.cycle_done;
        s_running = s_persist.running != 0;
        s_total_ms = s_persist.total_ms;
        s_remaining_ms = s_persist.remaining_ms;
        s_last_tick_ms = now_ms();
        ESP_LOGI(TAG, "restored %s session: %u ms remaining, %s",
                 s_phase == POMO_PHASE_WORK ? "focus" :
                 (s_phase == POMO_PHASE_SHORT ? "short break" : "long break"),
                 (unsigned)s_remaining_ms, s_running ? "running" : "paused");
    } else {
        s_phase = POMO_PHASE_IDLE;
        s_running = false;
        s_total_ms = 0;
        s_remaining_ms = 0;
        persist_locked();
    }
}

void pomodoro_tick(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    tick_locked();
    if (s_lock) xSemaphoreGive(s_lock);
}

void pomodoro_command(pomo_cmd_t cmd)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);

    if (s_phase != POMO_PHASE_IDLE && s_running) {
        tick_locked();
    }

    switch (cmd) {
    case POMO_CMD_TOGGLE:
        if (s_phase == POMO_PHASE_IDLE) {
            start_phase_locked(POMO_PHASE_WORK, true);
        } else if (s_running) {
            s_running = false;
        } else {
            s_running = true;
            s_last_tick_ms = now_ms();
        }
        break;
    case POMO_CMD_START:
        if (s_phase == POMO_PHASE_IDLE) {
            start_phase_locked(POMO_PHASE_WORK, true);
        } else if (!s_running) {
            s_running = true;
            s_last_tick_ms = now_ms();
        }
        break;
    case POMO_CMD_PAUSE:
        s_running = false;
        break;
    case POMO_CMD_SKIP:
        if (s_phase != POMO_PHASE_IDLE) {
            advance_locked(false);
        }
        break;
    case POMO_CMD_RESET:
        s_phase = POMO_PHASE_IDLE;
        s_running = false;
        s_cycle_done = 0;
        s_total_ms = 0;
        s_remaining_ms = 0;
        break;
    case POMO_CMD_FOCUS:
        start_phase_locked(POMO_PHASE_WORK, true);
        break;
    case POMO_CMD_SHORT:
        start_phase_locked(POMO_PHASE_SHORT, true);
        break;
    case POMO_CMD_LONG:
        start_phase_locked(POMO_PHASE_LONG, true);
        break;
    default:
        break;
    }

    persist_locked();
    if (s_lock) xSemaphoreGive(s_lock);
}

void pomodoro_snapshot(pomo_snapshot_t *out)
{
    if (!out) return;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);

    memset(out, 0, sizeof(*out));
    out->phase = s_phase;
    out->running = s_running;
    out->remaining_ms = s_remaining_ms;
    out->total_ms = s_total_ms;
    out->cycle_done = s_cycle_done;
    out->total_sessions = s_stats.total_sessions;
    out->total_minutes = s_stats.total_minutes;
    uint32_t now = now_ms();
    out->celebrate = s_celebrate_until && (int32_t)(now - s_celebrate_until) < 0;
    uint32_t code = 0;
    local_day_code(&code);
    out->today_count = stats_count_for_day(code);

    if (s_lock) xSemaphoreGive(s_lock);
}

void pomodoro_week(pomo_day_t out[7])
{
    if (!out) return;
    time_t now = time(NULL);
    if (now < (time_t)1700000000) {
        memset(out, 0, sizeof(pomo_day_t) * 7);
        return;
    }

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < 7; ++i) {
        time_t t = now - (time_t)(6 - i) * 86400;
        struct tm tm;
        localtime_r(&t, &tm);
        uint32_t code = (uint32_t)(tm.tm_year + 1900) * 10000u +
                        (uint32_t)(tm.tm_mon + 1) * 100u + (uint32_t)tm.tm_mday;
        out[i].date = code;
        out[i].count = stats_count_for_day(code);
    }
    if (s_lock) xSemaphoreGive(s_lock);
}
