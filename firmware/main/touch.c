#include "touch.h"

#include <inttypes.h>

#include "driver/touch_sens.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "soc/touch_sensor_channel.h"

static const char *TAG = "touch";

static touch_sensor_handle_t s_sensor;
static touch_channel_handle_t s_channel;
static uint32_t s_threshold;
static bool s_ready;
static bool s_pressed;
static bool s_fired;
static int64_t s_press_start_ms;

/* GPIO32 is touch channel 9 on the classic ESP32. */
#define POMO_TOUCH_CHANNEL TOUCH_PAD_GPIO32_CHANNEL
#define POMO_TOUCH_LONG_PRESS_MS 2500

bool touch_init(void)
{
    s_ready = false;

    touch_sensor_sample_config_t sample_cfg[1] = {
        TOUCH_SENSOR_V1_DEFAULT_SAMPLE_CONFIG(5.0, TOUCH_VOLT_LIM_L_0V5, TOUCH_VOLT_LIM_H_1V7)
    };
    touch_sensor_config_t sens_cfg = TOUCH_SENSOR_DEFAULT_BASIC_CONFIG(1, sample_cfg);
    esp_err_t err = touch_sensor_new_controller(&sens_cfg, &s_sensor);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_new_controller: %s", esp_err_to_name(err));
        return false;
    }

    touch_channel_config_t chan_cfg = {
        .abs_active_thresh = {1000},
        .charge_speed = TOUCH_CHARGE_SPEED_7,
        .init_charge_volt = TOUCH_INIT_CHARGE_VOLT_DEFAULT,
        .group = TOUCH_CHAN_TRIG_GROUP_BOTH,
    };
    err = touch_sensor_new_channel(s_sensor, POMO_TOUCH_CHANNEL, &chan_cfg, &s_channel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_new_channel: %s", esp_err_to_name(err));
        return false;
    }

    touch_sensor_filter_config_t filter_cfg = TOUCH_SENSOR_DEFAULT_FILTER_CONFIG();
    err = touch_sensor_config_filter(s_sensor, &filter_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_config_filter: %s", esp_err_to_name(err));
        return false;
    }

    err = touch_sensor_enable(s_sensor);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_enable: %s", esp_err_to_name(err));
        return false;
    }

    /* Initial scans establish the channel data before the first reading. */
    for (int i = 0; i < 3; ++i) {
        err = touch_sensor_trigger_oneshot_scanning(s_sensor, 2000);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "touch initial scan: %s", esp_err_to_name(err));
            return false;
        }
    }
    touch_sensor_disable(s_sensor);

    /* Calibrate on the actual pad: idle reading, then threshold at 80% of it.
     * On ESP32 (touch v1) a finger lowers the reading. */
    uint32_t baseline = 0;
    err = touch_channel_read_data(s_channel, TOUCH_CHAN_DATA_TYPE_SMOOTH, &baseline);
    if (err != ESP_OK || baseline == 0) {
        ESP_LOGE(TAG, "touch baseline read failed: %s, value %" PRIu32,
                 esp_err_to_name(err), baseline);
        return false;
    }
    uint32_t threshold = baseline * 80 / 100;
    if (threshold < 1) threshold = 1;
    chan_cfg.abs_active_thresh[0] = threshold;
    err = touch_sensor_reconfig_channel(s_channel, &chan_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_reconfig_channel: %s", esp_err_to_name(err));
        return false;
    }

    err = touch_sensor_enable(s_sensor);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_enable (2): %s", esp_err_to_name(err));
        return false;
    }
    err = touch_sensor_start_continuous_scanning(s_sensor);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch_sensor_start_continuous_scanning: %s", esp_err_to_name(err));
        return false;
    }

    s_threshold = threshold;
    s_ready = true;
    ESP_LOGI(TAG, "touch ready: baseline=%" PRIu32 ", threshold=%" PRIu32,
             baseline, threshold);
    return true;
}

int touch_poll(void)
{
    if (!s_ready) {
        return 0;
    }

    uint32_t value = 0;
    if (touch_channel_read_data(s_channel, TOUCH_CHAN_DATA_TYPE_SMOOTH, &value) != ESP_OK) {
        return 0;
    }

    const bool now_pressed = value < s_threshold;
    const int64_t now_ms = esp_timer_get_time() / 1000;
    int events = 0;

    if (now_pressed) {
        if (!s_pressed) {
            s_pressed = true;
            s_fired = false;
            s_press_start_ms = now_ms;
        }
        if (!s_fired && now_ms - s_press_start_ms >= POMO_TOUCH_LONG_PRESS_MS) {
            s_fired = true;
            events |= POMO_TOUCH_LONG;
        }
    } else {
        if (s_pressed && !s_fired && now_ms - s_press_start_ms < 800) {
            events |= POMO_TOUCH_TAP;
        }
        s_pressed = false;
        s_fired = false;
    }
    return events;
}
