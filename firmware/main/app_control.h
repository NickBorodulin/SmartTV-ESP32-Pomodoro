#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Store a one-shot RTC flag and restart into Wi-Fi setup mode (AP + QR).
 * Does not return. */
void app_request_setup(void);

#ifdef __cplusplus
}
#endif
