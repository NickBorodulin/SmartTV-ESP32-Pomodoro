#pragma once

/* Pomodoro firmware version. Keep this in sync with PROJECT_VER in
 * firmware/CMakeLists.txt. */
#define POMO_VERSION "0.14.1"

/* GeekMagic SmallTV Pro (ESP32-D0WD-V3, 8 MB, 240x240 ST7789V).
 * The panel has no CS line: CS is tied to GND, so SPI mode 3 is mandatory. */
#define PIN_LCD_SCLK       18
#define PIN_LCD_MOSI       23
#define PIN_LCD_DC         2
#define PIN_LCD_RST        4
#define PIN_LCD_BACKLIGHT  25   /* active-low: 0 = backlight on */

#define LCD_H_RES          240
#define LCD_V_RES          240
#define LCD_SPI_MODE       3
#define LCD_PIXEL_CLOCK_HZ (40 * 1000 * 1000)  /* 40 MHz: safe value tested on device */

/* Initial panel geometry. If the picture comes up rotated or mirrored,
 * change these and rebuild. */
#define LCD_SWAP_XY        0
#define LCD_MIRROR_X       0
#define LCD_MIRROR_Y       0
#define LCD_INVERT_COLOR   1
#define LCD_BGR_ORDER      0

/* Setup access point: on only in SETUP mode. */
#define POMO_AP_SSID       "Pomodoro-Setup"
#define POMO_AP_PASS       "pomodoro"
#define POMO_AP_IP         "192.168.4.1"

/* POSIX TZ for Moscow (UTC+3, no DST). */
#define POMO_TZ            "MSK-3"

/* NVS namespace used for Pomodoro's own settings. */
#define POMO_NVS_NAMESPACE "pomo"
