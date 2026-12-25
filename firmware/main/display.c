#include "display.h"
#include "board.h"
#include "font8x8.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "display";

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_flush_done;
static bool s_backlight_ready;

/* One horizontal band of the screen: 240 x 16 x 2 = 7680 bytes. Stored in
 * ST7789 big-endian RGB565 byte order (the esp_lcd SPI driver sends it
 * as-is). Rendering the UI band by band keeps ~107 KB of DRAM free for
 * Wi-Fi, lwIP and HTTP compared with a full 240x240 framebuffer. */
static uint16_t s_band[LCD_H_RES * DISPLAY_BAND_HEIGHT] __attribute__((aligned(4)));
static uint16_t *s_frame; /* optional full 240x240 RGB565 frame for tear-free updates */
static uint8_t *s_frame8; /* fallback: 8-bit palette frame (57.6 KB) */
static uint16_t *s_draw = s_band;
static uint8_t *s_draw8;
static uint16_t s_palette[256];
static int s_palette_n;
static uint16_t s_pal_last_color;
static uint8_t s_pal_last_idx;
static int s_band_y;

static inline uint16_t swap16(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}

static uint8_t frame8_index(uint16_t color)
{
    if (s_palette_n > 0 && color == s_pal_last_color && s_pal_last_idx < s_palette_n)
        return s_pal_last_idx;
    for (int i = 0; i < s_palette_n; ++i) {
        if (s_palette[i] == color) {
            s_pal_last_color = color;
            s_pal_last_idx = (uint8_t)i;
            return (uint8_t)i;
        }
    }
    if (s_palette_n < 256) {
        int i = s_palette_n++;
        s_palette[i] = color;
        s_pal_last_color = color;
        s_pal_last_idx = (uint8_t)i;
        return (uint8_t)i;
    }
    int cr = (color >> 11) & 31, cg = (color >> 5) & 63, cb = color & 31;
    int best = 0;
    long bestd = -1;
    for (int i = 0; i < 256; ++i) {
        int r = (s_palette[i] >> 11) & 31, g = (s_palette[i] >> 5) & 63, b = s_palette[i] & 31;
        long d = (long)(r - cr) * (r - cr) * 4 + (long)(g - cg) * (g - cg) +
                 (long)(b - cb) * (b - cb) * 4;
        if (bestd < 0 || d < bestd) { bestd = d; best = i; }
    }
    s_pal_last_color = color;
    s_pal_last_idx = (uint8_t)best;
    return (uint8_t)best;
}

static bool IRAM_ATTR color_done_cb(esp_lcd_panel_io_handle_t io,
                                    esp_lcd_panel_io_event_data_t *edata,
                                    void *user_ctx)
{
    (void)io;
    (void)edata;
    (void)user_ctx;
    BaseType_t woken = pdFALSE;
    if (s_flush_done) {
        xSemaphoreGiveFromISR(s_flush_done, &woken);
    }
    return woken == pdTRUE;
}

esp_err_t display_init(void)
{
    s_flush_done = xSemaphoreCreateBinary();
    if (!s_flush_done) {
        return ESP_ERR_NO_MEM;
    }

    /* Backlight: LEDC PWM on GPIO25, active-low. Start fully off; main()
     * applies the saved brightness right after display_init(). */
    ledc_timer_config_t ledc_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));
    ledc_channel_config_t ledc_channel = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .gpio_num = PIN_LCD_BACKLIGHT,
        .duty = 1023,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
    s_backlight_ready = true;

    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * DISPLAY_BAND_HEIGHT * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    /* CS is tied to GND on the SmallTV Pro PCB, hence cs_gpio_num = -1
     * and SPI mode 3. */
    esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = -1,
        .dc_gpio_num = PIN_LCD_DC,
        .spi_mode = LCD_SPI_MODE,
        .pclk_hz = LCD_PIXEL_CLOCK_HZ,
        .trans_queue_depth = 4,
        .on_color_trans_done = color_done_cb,
        .user_ctx = NULL,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                             &io_config, &s_io));

    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_BGR_ORDER ? LCD_RGB_ELEMENT_ORDER_BGR
                                       : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(s_io, &panel_config, &s_panel));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    if (LCD_SWAP_XY) {
        ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, true));
    }
    if (LCD_MIRROR_X || LCD_MIRROR_Y) {
        ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, LCD_MIRROR_X, LCD_MIRROR_Y));
    }
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, LCD_INVERT_COLOR));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
        display_begin_band(y);
        display_clear(0x0000);
        display_flush();
    }
    ESP_LOGI(TAG, "ST7789 240x240 initialised, SPI %d MHz", LCD_PIXEL_CLOCK_HZ / 1000000);
    return ESP_OK;
}

void display_try_full_frame(void)
{
    if (s_frame || s_frame8) return;
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    size_t freemem = heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    ESP_LOGI(TAG, "heap before full-frame: free=%u largest=%u",
             (unsigned)freemem, (unsigned)largest);
    if (largest >= (size_t)LCD_H_RES * LCD_V_RES * 2 + 24000u) {
        s_frame = heap_caps_malloc((size_t)LCD_H_RES * LCD_V_RES * 2,
                                   MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        if (s_frame) {
            ESP_LOGI(TAG, "using RGB565 full frame buffer (115200 bytes)");
            return;
        }
    }
    if (largest >= (size_t)LCD_H_RES * LCD_V_RES + 16000u) {
        s_frame8 = heap_caps_malloc((size_t)LCD_H_RES * LCD_V_RES,
                                    MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        if (s_frame8) {
            ESP_LOGI(TAG, "using 8-bit palette full frame buffer (57600 bytes)");
            return;
        }
    }
    ESP_LOGW(TAG, "full frame skipped, keeping band mode (heap fragmentation?)");
}

void display_begin_band(int y)
{
    if (y < 0 || y + DISPLAY_BAND_HEIGHT > LCD_V_RES) {
        y = 0;
    }
    s_band_y = y;
    if (s_frame8) {
        if (y == 0) {
            s_palette_n = 0;
            s_pal_last_color = 0;
            s_pal_last_idx = 0;
        }
        s_draw8 = s_frame8 + (size_t)y * LCD_H_RES;
    }
    s_draw = s_frame ? s_frame + (size_t)y * LCD_H_RES : s_band;
}

void display_set_backlight(int percent)
{
    if (!s_backlight_ready) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    /* Active-low: LEDC duty is the high time, so invert the percentage. */
    uint32_t duty = (uint32_t)(100 - percent) * 1023u / 100u;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void display_clear(uint16_t color565)
{
    if (s_frame8) {
        uint8_t idx = frame8_index(color565);
        memset(s_draw8, idx, (size_t)LCD_H_RES * DISPLAY_BAND_HEIGHT);
        return;
    }
    const uint16_t v = swap16(color565);
    for (size_t i = 0; i < (size_t)LCD_H_RES * DISPLAY_BAND_HEIGHT; ++i) {
        s_draw[i] = v;
    }
}

void display_fill_rect(int x, int y, int w, int h, uint16_t color565)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > LCD_H_RES) x1 = LCD_H_RES;
    if (y0 < s_band_y) y0 = s_band_y;
    if (y1 > s_band_y + DISPLAY_BAND_HEIGHT) y1 = s_band_y + DISPLAY_BAND_HEIGHT;
    if (x1 <= x0 || y1 <= y0) return;

    if (s_frame8) {
        uint8_t idx = frame8_index(color565);
        for (int py = y0; py < y1; ++py) {
            uint8_t *row = &s_draw8[(py - s_band_y) * LCD_H_RES];
            memset(row + x0, idx, (size_t)(x1 - x0));
        }
        return;
    }
    const uint16_t v = swap16(color565);
    for (int py = y0; py < y1; ++py) {
        uint16_t *row = &s_draw[(py - s_band_y) * LCD_H_RES];
        for (int px = x0; px < x1; ++px) {
            row[px] = v;
        }
    }
}

/* Decode one UTF-8 codepoint. Invalid bytes become U+FFFD and consume one. */
static uint32_t utf8_next(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    uint32_t cp = 0xFFFD;
    int n = 0;
    if (p[0] < 0x80) { cp = p[0]; n = 1; }
    else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
        cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        n = 2;
    } else if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
               (p[2] & 0xC0) == 0x80) {
        cp = ((uint32_t)(p[0] & 0x0F) << 12) |
             ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        n = 3;
    } else if ((p[0] & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
               (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
        cp = ((uint32_t)(p[0] & 0x07) << 18) |
             ((uint32_t)(p[1] & 0x3F) << 12) | ((uint32_t)(p[2] & 0x3F) << 6) |
             (p[3] & 0x3F);
        n = 4;
    } else {
        n = 1;
    }
    *pp = p + n;
    return cp;
}

void display_draw_text(int x, int y, const char *text, int scale, uint16_t color565)
{
    if (!text || scale < 1) return;
    int cx = x;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp < 0x20) cp = '?';
        const font8x8_glyph_t *g = font8x8_find((uint16_t)cp);
        if (!g) g = font8x8_find('?');
        const uint8_t *rows = g->rows;
        for (int ry = 0; ry < 8; ++ry) {
            uint8_t bits = rows[ry];
            int py = y + ry * scale;
            if (py + scale <= s_band_y || py >= s_band_y + DISPLAY_BAND_HEIGHT) continue;
            for (int rx = 0; rx < 8; ++rx) {
                if (bits & (1u << rx)) {
                    int px = cx + rx * scale;
                    display_fill_rect(px, py, scale, scale, color565);
                }
            }
        }
        cx += 8 * scale;
    }
}

int display_text_width(const char *text, int scale)
{
    if (!text || scale < 1) return 0;
    int n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) { utf8_next(&p); ++n; }
    return n * 8 * scale;
}

int display_text_width_6x8(const char *text, int scale)
{
    if (!text || scale < 1) return 0;
    int n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) { utf8_next(&p); ++n; }
    return n ? n * 6 * scale - scale : 0;
}

/* Facepacks from the original gallery use a 6x8 glyph cell; scale our 8x8
 * glyph horizontally to six columns (OR of the covering source columns). */
void display_draw_text_6x8(int x, int y, const char *text, int scale, uint16_t color565)
{
    if (!text || scale < 1) return;
    int cx = x;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp < 0x20) cp = '?';
        const font8x8_glyph_t *g = font8x8_find((uint16_t)cp);
        if (!g) g = font8x8_find('?');
        for (int ry = 0; ry < 8; ++ry) {
            uint8_t bits = g->rows[ry];
            int py = y + ry * scale;
            if (py + scale <= s_band_y || py >= s_band_y + DISPLAY_BAND_HEIGHT) continue;
            uint8_t nb = 0;
            for (int rx = 0; rx < 6; ++rx) {
                int lo = rx * 8 / 6;
                int hi = (rx + 1) * 8 / 6;
                for (int sx = lo; sx < hi; ++sx) {
                    if (bits & (1u << sx)) { nb |= (uint8_t)(1u << rx); break; }
                }
            }
            for (int rx = 0; rx < 6; ++rx) {
                if (!(nb & (1u << rx))) continue;
                int px = cx + rx * scale;
                display_fill_rect(px, py, scale, scale, color565);
            }
        }
        cx += 6 * scale;
    }
}

void display_draw_mono(int x, int y, const uint8_t *bits, int w, int h,
                       int stride, uint16_t color0, uint16_t color1)
{
    if (!bits || w <= 0 || h <= 0 || stride <= 0) return;
    for (int row = 0; row < h; ++row) {
        const int yy = y + row;
        if (yy < s_band_y || yy >= s_band_y + DISPLAY_BAND_HEIGHT) continue;
        const uint8_t *src = bits + (size_t)row * stride;
        for (int col = 0; col < w; ++col) {
            const int xx = x + col;
            if (xx < 0 || xx >= LCD_H_RES) continue;
            const bool light = (src[col >> 3] & (0x80 >> (col & 7))) != 0;
            display_fill_rect(xx, yy, 1, 1, light ? color1 : color0);
        }
    }
}

void display_flush(void)
{
    if (s_frame8) {
        if (s_band_y != LCD_V_RES - DISPLAY_BAND_HEIGHT) return;
        while (xSemaphoreTake(s_flush_done, 0) == pdTRUE) {
        }
        for (int y = 0; y < LCD_V_RES; y += DISPLAY_BAND_HEIGHT) {
            for (int i = 0; i < LCD_H_RES * DISPLAY_BAND_HEIGHT; ++i)
                s_band[i] = swap16(s_palette[s_frame8[(size_t)y * LCD_H_RES + i]]);
            esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, y, LCD_H_RES,
                                                      y + DISPLAY_BAND_HEIGHT, s_band);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "palette frame draw_bitmap failed: %s", esp_err_to_name(err));
                return;
            }
            if (xSemaphoreTake(s_flush_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
                ESP_LOGW(TAG, "display palette frame timeout");
                return;
            }
        }
        return;
    }
    if (s_frame) {
        /* The band loop calls flush once per strip. Accumulate all of them in
         * the offscreen frame, then send the complete image in one SPI DMA
         * transaction at the last strip. */
        if (s_band_y != LCD_V_RES - DISPLAY_BAND_HEIGHT) return;
        while (xSemaphoreTake(s_flush_done, 0) == pdTRUE) {
        }
        esp_err_t ferr = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, LCD_H_RES,
                                                   LCD_V_RES, s_frame);
        if (ferr != ESP_OK) {
            ESP_LOGE(TAG, "full-frame draw_bitmap failed: %s", esp_err_to_name(ferr));
            return;
        }
        if (xSemaphoreTake(s_flush_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
            ESP_LOGW(TAG, "display full-frame flush timeout");
        }
        return;
    }
    /* Drop a stale completion if an earlier flush timed out. */
    while (xSemaphoreTake(s_flush_done, 0) == pdTRUE) {
        /* empty */
    }
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, s_band_y, LCD_H_RES,
                                               s_band_y + DISPLAY_BAND_HEIGHT, s_band);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "draw_bitmap failed: %s", esp_err_to_name(err));
        return;
    }
    if (xSemaphoreTake(s_flush_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGW(TAG, "display DMA flush timeout");
    }
}

bool display_full_frame(void)
{
    return s_frame != NULL || s_frame8 != NULL;
}
