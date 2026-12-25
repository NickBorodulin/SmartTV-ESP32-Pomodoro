#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERROR_CHECK(x) do { (void)(x); } while (0)
char *esp_err_to_name(esp_err_t);
