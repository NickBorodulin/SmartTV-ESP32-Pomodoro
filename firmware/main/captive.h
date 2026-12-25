#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Start a tiny wildcard DNS server (UDP/53) that resolves every A query to
 * 192.168.4.1. Call only in SETUP mode, after Wi-Fi is started. */
void captive_portal_start(void);

#ifdef __cplusplus
}
#endif
