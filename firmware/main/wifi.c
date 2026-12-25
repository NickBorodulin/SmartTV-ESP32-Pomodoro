#include "wifi.h"
#include "board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

static const char *TAG = "wifi";

#define WIFI_LIST_VERSION 1

typedef struct {
    char ssid[33];
    char pass[65];
} wifi_net_t;

/* Kept in NVS as one blob ("wifi_list") in the "pomo" namespace. The old
 * single-network keys (ssid/pass) are still written as a fallback for a
 * downgrade / migration. */
typedef struct {
    uint8_t version;
    uint8_t count;
    uint8_t reserved[2];
    wifi_net_t net[WIFI_MAX_SAVED];
} wifi_store_t;

static wifi_store_t s_store;
static char s_ssid[33]; /* currently configured STA network (for the UI) */
static char s_pass[65];
static bool s_have_creds;
static bool s_connected;
static bool s_setup_mode;
static esp_ip4_addr_t s_ip;
static uint32_t s_last_attempt_ms;
static int s_attempts;
static int s_active_idx = -1;

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void copy_bounded(char *dst, size_t cap, const char *src)
{
    if (cap == 0) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static bool store_save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(POMO_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open: %s", esp_err_to_name(err));
        return false;
    }
    s_store.version = WIFI_LIST_VERSION;
    s_store.reserved[0] = s_store.reserved[1] = 0;
    err = nvs_set_blob(h, "wifi_list", &s_store, sizeof(s_store));
    if (err == ESP_OK) {
        err = nvs_set_str(h, "ssid", s_store.count ? s_store.net[0].ssid : "");
    }
    if (err == ESP_OK) {
        err = nvs_set_str(h, "pass", s_store.count ? s_store.net[0].pass : "");
    }
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving Wi-Fi list failed: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

/* Add at the front, update an existing SSID, or drop the oldest when full. */
static bool store_add_raw(const char *ssid, const char *pass)
{
    if (!ssid || !pass) return false;
    size_t sl = strlen(ssid);
    size_t pl = strlen(pass);
    if (sl == 0 || sl > 32 || pl > 64) return false;

    int found = -1;
    for (int i = 0; i < s_store.count; ++i) {
        if (strcmp(s_store.net[i].ssid, ssid) == 0) {
            found = i;
            break;
        }
    }

    if (found < 0) {
        int newcount = s_store.count < WIFI_MAX_SAVED ? s_store.count + 1 : WIFI_MAX_SAVED;
        for (int i = newcount - 1; i > 0; --i) {
            s_store.net[i] = s_store.net[i - 1];
        }
        s_store.count = (uint8_t)newcount;
    } else if (found > 0) {
        wifi_net_t tmp = s_store.net[found];
        for (int i = found; i > 0; --i) {
            s_store.net[i] = s_store.net[i - 1];
        }
        s_store.net[0] = tmp;
    }

    memset(&s_store.net[0], 0, sizeof(s_store.net[0]));
    copy_bounded(s_store.net[0].ssid, sizeof(s_store.net[0].ssid), ssid);
    copy_bounded(s_store.net[0].pass, sizeof(s_store.net[0].pass), pass);
    return true;
}

static void store_load(void)
{
    memset(&s_store, 0, sizeof(s_store));
    s_store.version = WIFI_LIST_VERSION;
    bool migrated = false;

    nvs_handle_t h;
    if (nvs_open(POMO_NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        wifi_store_t tmp;
        size_t len = sizeof(tmp);
        if (nvs_get_blob(h, "wifi_list", &tmp, &len) == ESP_OK &&
            len == sizeof(tmp) && tmp.version == WIFI_LIST_VERSION &&
            tmp.count <= WIFI_MAX_SAVED) {
            bool valid = true;
            for (int i = 0; i < tmp.count; ++i) {
                tmp.net[i].ssid[32] = '\0';
                tmp.net[i].pass[64] = '\0';
                if (tmp.net[i].ssid[0] == '\0') valid = false;
            }
            if (valid) s_store = tmp;
        }

        if (s_store.count == 0) {
            /* Migration from v0.3.x: one pair of ssid/pass keys. */
            char old_ssid[33] = "";
            char old_pass[65] = "";
            size_t sl = sizeof(old_ssid);
            size_t pl = sizeof(old_pass);
            if (nvs_get_str(h, "ssid", old_ssid, &sl) == ESP_OK &&
                old_ssid[0] != '\0' &&
                nvs_get_str(h, "pass", old_pass, &pl) == ESP_OK) {
                if (store_add_raw(old_ssid, old_pass)) {
                    migrated = true;
                    ESP_LOGI(TAG, "migrated saved Wi-Fi '%s' into the network list", old_ssid);
                }
            }
        }
        nvs_close(h);
    }

    if (s_store.count == 0) {
        /* First boot after switching from the stock firmware: the Wi-Fi
         * driver may still hold stock credentials in its own NVS namespace. */
        wifi_config_t cur;
        memset(&cur, 0, sizeof(cur));
        if (esp_wifi_get_config(WIFI_IF_STA, &cur) == ESP_OK && cur.sta.ssid[0] != '\0') {
            char ssid[33];
            char pass[65];
            memcpy(ssid, cur.sta.ssid, 32);
            ssid[32] = '\0';
            memcpy(pass, cur.sta.password, 64);
            pass[64] = '\0';
            if (store_add_raw(ssid, pass)) {
                migrated = true;
                ESP_LOGI(TAG, "reusing Wi-Fi config stored by the previous firmware (SSID '%s')", ssid);
            }
        }
    }

    if (migrated) store_save();
    ESP_LOGI(TAG, "saved Wi-Fi networks: %u", (unsigned)s_store.count);
}

static bool apply_index(int idx)
{
    if (idx < 0 || idx >= s_store.count) return false;
    wifi_config_t sta;
    memset(&sta, 0, sizeof(sta));
    copy_bounded((char *)sta.sta.ssid, sizeof(sta.sta.ssid), s_store.net[idx].ssid);
    copy_bounded((char *)sta.sta.password, sizeof(sta.sta.password), s_store.net[idx].pass);
    sta.sta.threshold.authmode = s_store.net[idx].pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &sta);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config: %s", esp_err_to_name(err));
        return false;
    }
    copy_bounded(s_ssid, sizeof(s_ssid), s_store.net[idx].ssid);
    copy_bounded(s_pass, sizeof(s_pass), s_store.net[idx].pass);
    s_active_idx = idx;
    s_attempts = 0;
    s_last_attempt_ms = 0;
    return true;
}

/* Blocking scan (2-4 s) used at boot and occasionally while reconnecting.
 * Returns the index of the strongest remembered network found, or -1. */
static int select_strongest_known(void)
{
    if (s_store.count == 0) return -1;

    wifi_scan_config_t scan_cfg = {0};
    scan_cfg.show_hidden = false;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_cfg.scan_time.active.min = 100;
    scan_cfg.scan_time.active.max = 300;

    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan for saved networks failed: %s", esp_err_to_name(err));
        return -1;
    }
    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    if (total == 0) return -1;
    if (total > 40) total = 40;

    wifi_ap_record_t *recs = calloc(total, sizeof(*recs));
    if (!recs) return -1;
    uint16_t number = total;
    err = esp_wifi_scan_get_ap_records(&number, recs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_scan_get_ap_records: %s", esp_err_to_name(err));
        free(recs);
        return -1;
    }

    int best = -1;
    int best_rssi = -128;
    for (int i = 0; i < number; ++i) {
        if (recs[i].ssid[0] == '\0') continue;
        for (int j = 0; j < s_store.count; ++j) {
            if (strncmp((const char *)recs[i].ssid, s_store.net[j].ssid, 32) == 0 &&
                recs[i].rssi > best_rssi) {
                best = j;
                best_rssi = recs[i].rssi;
            }
        }
    }
    free(recs);
    if (best >= 0) {
        if (best != s_active_idx) {
            ESP_LOGI(TAG, "strongest saved network: '%s' (%d dBm) -> index %d",
                     s_store.net[best].ssid, best_rssi, best);
        }
        apply_index(best);
    }
    return best;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = (const wifi_event_sta_disconnected_t *)data;
        s_connected = false;
        ESP_LOGW(TAG, "station disconnected (reason %d)", e ? e->reason : -1);
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        s_ip = e->ip_info.ip;
        s_connected = true;
        s_attempts = 0;
        s_last_attempt_ms = 0;
        ESP_LOGI(TAG, "got IP: " IPSTR, IP2STR(&s_ip));
        return;
    }
}

int wifi_init(bool force_setup)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    store_load();
    s_have_creds = s_store.count > 0;
    s_setup_mode = force_setup || !s_have_creds;

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL));

    if (s_setup_mode) {
        /* APSTA is needed only so that the station interface can scan for
         * nearby networks while the setup AP stays up. We never call
         * esp_wifi_connect() in setup mode. */
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
        wifi_config_t ap = {0};
        copy_bounded((char *)ap.ap.ssid, sizeof(ap.ap.ssid), POMO_AP_SSID);
        ap.ap.ssid_len = (uint8_t)strlen(POMO_AP_SSID);
        copy_bounded((char *)ap.ap.password, sizeof(ap.ap.password), POMO_AP_PASS);
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
        ap.ap.channel = 1;
        ap.ap.max_connection = 4;
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
        ESP_ERROR_CHECK(esp_wifi_start());
        esp_wifi_set_ps(WIFI_PS_NONE);
        ESP_LOGI(TAG, "SETUP mode: AP '%s' up at %s (%s)", POMO_AP_SSID, POMO_AP_IP,
                 force_setup ? "requested" : "no saved network");
        return 0;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    apply_index(0); /* fallback if the scan below fails */
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);

    /* Prefer the strongest of the remembered networks. This runs before the
     * first esp_wifi_connect(), so it does not disturb a connection. */
    select_strongest_known();
    ESP_LOGI(TAG, "CLOCK mode: station only, chose '%s' (of %u saved)", s_ssid,
             (unsigned)s_store.count);
    return 0;
}

void wifi_loop(void)
{
    if (s_setup_mode || !s_have_creds || s_connected) {
        return;
    }
    uint32_t now = uptime_ms();
    if (s_last_attempt_ms == 0 || now - s_last_attempt_ms >= 5000) {
        s_last_attempt_ms = now;
        if (s_attempts > 0 && (s_attempts % 12) == 0) {
            /* A minute without a link: try another remembered network. */
            ESP_LOGI(TAG, "no link for a while; rescanning saved networks");
            esp_wifi_disconnect();
            select_strongest_known();
        }
        esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGD(TAG, "esp_wifi_connect: %s", esp_err_to_name(err));
        }
        s_attempts++;
        s_last_attempt_ms = now; /* apply_index() above may have cleared it */
    }
}

bool wifi_is_connected(void)
{
    return s_connected;
}

bool wifi_has_credentials(void)
{
    return s_have_creds;
}

bool wifi_in_setup_mode(void)
{
    return s_setup_mode;
}

int wifi_scan_networks(wifi_scan_item_t *out, int max_items)
{
    if (!s_setup_mode || !out || max_items <= 0) {
        return -1;
    }

    wifi_scan_config_t scan_cfg = {0};
    scan_cfg.show_hidden = false;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_cfg.scan_time.active.min = 100;
    scan_cfg.scan_time.active.max = 300;

    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_scan_start: %s", esp_err_to_name(err));
        return -1;
    }

    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    if (total == 0) {
        return 0;
    }
    if (total > 40) total = 40;

    wifi_ap_record_t *recs = calloc(total, sizeof(*recs));
    if (!recs) {
        return -1;
    }
    uint16_t number = total;
    err = esp_wifi_scan_get_ap_records(&number, recs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_scan_get_ap_records: %s", esp_err_to_name(err));
        free(recs);
        return -1;
    }

    int n = 0;
    for (int i = 0; i < number; ++i) {
        if (recs[i].ssid[0] == '\0') continue;
        char ssid[33];
        memcpy(ssid, recs[i].ssid, 32);
        ssid[32] = '\0';

        int idx = -1;
        for (int j = 0; j < n; ++j) {
            if (strcmp(out[j].ssid, ssid) == 0) {
                idx = j;
                break;
            }
        }
        if (idx >= 0) {
            if (recs[i].rssi > out[idx].rssi) {
                out[idx].rssi = recs[i].rssi;
                out[idx].channel = recs[i].primary;
                out[idx].secure = recs[i].authmode != WIFI_AUTH_OPEN;
            }
        } else if (n < max_items) {
            memset(&out[n], 0, sizeof(out[n]));
            strcpy(out[n].ssid, ssid);
            out[n].rssi = recs[i].rssi;
            out[n].channel = recs[i].primary;
            out[n].secure = recs[i].authmode != WIFI_AUTH_OPEN;
            n++;
        }
    }
    free(recs);

    for (int i = 0; i < n - 1; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (out[j].rssi > out[i].rssi) {
                wifi_scan_item_t tmp = out[i];
                out[i] = out[j];
                out[j] = tmp;
            }
        }
    }
    ESP_LOGI(TAG, "scan: %d networks", n);
    return n;
}

bool wifi_get_ip(char *out, size_t len)
{
    if (!out || len == 0) return false;
    if (!s_connected) {
        out[0] = '\0';
        return false;
    }
    snprintf(out, len, IPSTR, IP2STR(&s_ip));
    return true;
}

void wifi_get_ssid(char *out, size_t len)
{
    if (!out || len == 0) return;
    copy_bounded(out, len, s_ssid);
}

bool wifi_save_credentials(const char *ssid, const char *pass)
{
    if (!store_add_raw(ssid, pass)) return false;
    if (!store_save()) return false;
    s_have_creds = true;
    return true;
}

int wifi_get_saved_count(void)
{
    return s_store.count;
}

bool wifi_get_saved_ssid(int idx, char *out, size_t len)
{
    if (idx < 0 || idx >= s_store.count || !out || len == 0) return false;
    copy_bounded(out, len, s_store.net[idx].ssid);
    return true;
}

bool wifi_forget_network(int idx)
{
    if (idx < 0 || idx >= s_store.count) return false;
    for (int i = idx; i < s_store.count - 1; ++i) {
        s_store.net[i] = s_store.net[i + 1];
    }
    s_store.count--;
    memset(&s_store.net[s_store.count], 0, sizeof(s_store.net[0]));
    if (s_active_idx == idx) s_active_idx = -1;
    else if (idx >= 0 && s_active_idx > idx) s_active_idx--;
    s_have_creds = s_store.count > 0;
    return store_save();
}
