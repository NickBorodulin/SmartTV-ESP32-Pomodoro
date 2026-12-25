#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise the capacitive touch sensor on GPIO32 (touch channel 9).
 * Returns false if the touch peripheral could not be started; the rest of
 * the firmware keeps working. */
bool touch_init(void);

/* Event flags returned by touch_poll(). */
#define POMO_TOUCH_TAP  0x01
#define POMO_TOUCH_LONG 0x02

/* Call periodically from the main loop. Returns a bitmask of POMO_TOUCH_*:
 * LONG once when the pad has been held for ~2.5 s, TAP on release of a short
 * press that was not a long press. */
int touch_poll(void);

#ifdef __cplusplus
}
#endif
