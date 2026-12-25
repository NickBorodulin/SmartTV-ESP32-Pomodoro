#pragma once

#include <stdint.h>
#include "esp_err.h"

#define DISPLAY_BAND_HEIGHT 16

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise SPI + ST7789 and turn the backlight on. Returns ESP_OK on success. */
esp_err_t display_init(void);

/* The display is rendered in horizontal bands to keep RAM usage small.
 * Call display_begin_band(y), draw, then display_flush(). */
void display_begin_band(int y);

/* Draw into the current band, then wait for DMA to finish. */
void display_clear(uint16_t color565);
void display_fill_rect(int x, int y, int w, int h, uint16_t color565);
void display_draw_text(int x, int y, const char *text, int scale, uint16_t color565);
int  display_text_width(const char *text, int scale);
/* Condensed 6x8 text metrics used by facepacks (original pixel font is 6x8;
 * our multilingual Public Pixel table is 8x8 and is squeezed to 6 columns). */
void display_draw_text_6x8(int x, int y, const char *text, int scale, uint16_t color565);
int  display_text_width_6x8(const char *text, int scale);
/* 1-bit bitmap, MSB first. Bit 1 = color1, bit 0 = color0. */
void display_draw_mono(int x, int y, const uint8_t *bits, int w, int h,
                       int stride, uint16_t color0, uint16_t color1);
void display_flush(void);
/* After Wi-Fi/tasks are up, try to allocate an offscreen full frame so each
 * refresh is composed in RAM and then pushed quickly. Falls back to bands. */
void display_try_full_frame(void);
bool display_full_frame(void);

/* Backlight PWM brightness, 0..100 (LEDC on GPIO25, active-low). */
void display_set_backlight(int percent);

#ifdef __cplusplus
}
#endif
