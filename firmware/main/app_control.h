#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Store a one-shot RTC flag and restart into Wi-Fi setup mode (AP + QR).
 * Does not return. */
void app_request_setup(void);

/* Ask the main loop to show one of the five device screens (0..4).
 * The request is applied on the next loop iteration. */
void app_request_screen(uint8_t screen);
uint8_t app_current_screen(void);

#ifdef __cplusplus
}
#endif
