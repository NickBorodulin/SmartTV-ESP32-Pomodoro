#pragma once
#include <stdint.h>
typedef void *esp_http_client_handle_t;
typedef struct {
    const char *url;
    int timeout_ms;
    int buffer_size;
    int buffer_size_tx;
    int keep_alive_enable;
    void *crt_bundle_attach;
} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg);
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v);
int esp_http_client_open(esp_http_client_handle_t c, int n);
int esp_http_client_fetch_headers(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int n);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_close(esp_http_client_handle_t c);
int esp_http_client_cleanup(esp_http_client_handle_t c);
