#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEATHER_DAYS 3
#define WEATHER_HOURS 6

typedef struct {
    bool valid;
    float temp_c;
    int code;
    int humidity;
    float tmax[WEATHER_DAYS];
    float tmin[WEATHER_DAYS];
    int dcode[WEATHER_DAYS];
    char day[WEATHER_DAYS][11]; /* YYYY-MM-DD */
    uint8_t hour_count;          /* parsed hourly entries (0..WEATHER_HOURS) */
    char hour[WEATHER_HOURS][6]; /* HH:MM from Open-Meteo hourly.time */
    float htemp[WEATHER_HOURS];
    int hcode[WEATHER_HOURS];
    uint32_t updated_ms;        /* uptime at last successful fetch */
} weather_info_t;

/* Start the background Open-Meteo task (HTTP, no API key). */
void weather_init(void);

/* Wake the task and force a new request (settings changed / button). */
void weather_request_refresh(void);

/* Copy the last successful reading. Returns false if no reading yet. */
bool weather_get(weather_info_t *out);

/* Short ASCII description of a WMO weather code for the 240x240 screen. */
const char *weather_describe(int code);

/* UI helpers: convert Celsius to the selected display unit. */
float weather_display_temp(float celsius);
const char *weather_unit_symbol(void); /* UTF-8 "°C" or "°F" */
bool weather_rain_expected(void);

/* Open-Meteo geocoding (city search). Writes a JSON object with a results
 * array: {"ok":true,"results":[{"name":...,"admin1":...,"country":...,
 * "lat":..., "lon":...}, ...]}. Returns false on network/protocol error. */
bool weather_geocode_json(const char *query, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
