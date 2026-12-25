#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum number of remembered home networks. */
#define WIFI_MAX_SAVED 5

/* Initialise netif/event loop/Wi-Fi. Needs NVS already initialised.
 * force_setup (or having no saved credentials) selects SETUP mode (AP +
 * unassociated STA interface for scanning). Otherwise the station is started
 * in STA-only mode, scanning once to pick the strongest remembered network. */
int wifi_init(bool force_setup);

/* Call periodically from the main loop: retries the station connection. */
void wifi_loop(void);

bool wifi_is_connected(void);
bool wifi_has_credentials(void);
bool wifi_in_setup_mode(void);

typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    uint8_t secure;
} wifi_scan_item_t;

/* Scan Wi-Fi networks (SETUP mode only). Fills out up to max_items entries,
 * de-duplicated by SSID (strongest signal kept) and sorted by RSSI.
 * Returns the number of entries, or -1 on error. */
int wifi_scan_networks(wifi_scan_item_t *out, int max_items);

/* Returns true when the station has a DHCP address; fills out with "a.b.c.d". */
bool wifi_get_ip(char *out, size_t len);
void wifi_get_ssid(char *out, size_t len);

/* Add or update a network in the NVS list. Takes effect after restart. */
bool wifi_save_credentials(const char *ssid, const char *pass);

/* Saved-network list helpers (used by the settings page / JSON). */
int wifi_get_saved_count(void);
bool wifi_get_saved_ssid(int idx, char *out, size_t len);
bool wifi_forget_network(int idx);

#ifdef __cplusplus
}
#endif
