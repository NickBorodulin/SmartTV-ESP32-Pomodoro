#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Original smalltv-pomodoro Flip face: two Bebas digits cards with a
 * time-driven 3D flap animation plus weather/focus pills. Render one
 * 240x16 band per call (call from the board's band loop). */
void flip_face_render(time_t now, int band_y);

/* True while a minute-change flap animation still needs redraws. */
bool flip_face_animating(void);

/* True when the 150 ms weather-icon step changed and Flip needs a full
 * band render. A partial band flush is impossible without keeping the
 * whole frame: the driver's band buffer only holds one 240x16 strip. */
bool flip_face_weather_due(void);

/* Called whenever Flip is not the visible screen; forgets the previous
 * digits so returning to Flip draws them statically without a fake flip. */
void flip_face_leave(void);

/* Reusable original wxPixIcon renderer for the full-size Weather screen. */
void flip_weather_icon_draw(int x, int y, int scale, int code, bool day, uint16_t step);

#ifdef __cplusplus
}
#endif
