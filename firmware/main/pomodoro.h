#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    POMO_PHASE_IDLE = 0,
    POMO_PHASE_WORK = 1,
    POMO_PHASE_SHORT = 2,
    POMO_PHASE_LONG = 3,
} pomo_phase_t;

typedef enum {
    POMO_CMD_TOGGLE = 0,
    POMO_CMD_START,
    POMO_CMD_PAUSE,
    POMO_CMD_SKIP,
    POMO_CMD_RESET,
    POMO_CMD_FOCUS,
    POMO_CMD_SHORT,
    POMO_CMD_LONG,
} pomo_cmd_t;

typedef struct {
    pomo_phase_t phase;
    bool running;
    uint32_t remaining_ms;
    uint32_t total_ms;
    uint8_t cycle_done;
    uint16_t today_count;
    uint32_t total_sessions;
    uint32_t total_minutes;
    bool celebrate; /* a phase just completed: play the tomato end animation */
} pomo_snapshot_t;

typedef struct {
    uint32_t date;   /* YYYYMMDD, 0 if unknown */
    uint16_t count;
} pomo_day_t;

void pomodoro_init(void);

/* Call periodically from the main loop (e.g. every 100 ms). */
void pomodoro_tick(void);

void pomodoro_command(pomo_cmd_t cmd);
void pomodoro_snapshot(pomo_snapshot_t *out);

/* Seven local-calendar days, oldest first, with the current day last. */
void pomodoro_week(pomo_day_t out[7]);

#ifdef __cplusplus
}
#endif
