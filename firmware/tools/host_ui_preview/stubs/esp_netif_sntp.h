#pragma once
#include <stdbool.h>
#include <sys/time.h>
typedef struct {
    bool wait_for_sync;
    void (*sync_cb)(struct timeval *tv);
} esp_sntp_config_t;
#define ESP_SNTP_SERVER_LIST(...) 0
#define ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(n, ...) { false, 0 }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *cfg);
