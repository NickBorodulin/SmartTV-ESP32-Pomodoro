#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FACEPACK_MAX_JSON 24576
#define FACEPACK_MAX_ID 24

typedef enum {
    FACEPACK_KIND_CLOCK = 0,
    FACEPACK_KIND_APP = 1,
    FACEPACK_KIND_WEATHER = 2,
} facepack_kind_t;

/* Metadata for one installed package (for the web panel). */
typedef struct {
    char id[FACEPACK_MAX_ID];
    char name[40];
    uint8_t kind; /* facepack_kind_t */
    bool miniapp; /* legacy flag: kind == FACEPACK_KIND_APP */
} facepack_entry_t;

/* True for the three built-in faces, which are compiled into the firmware. */
bool facepack_is_builtin(const char *id);

/* Load the package selected in settings (or unload for built-in).
 * Call regularly from the main/render task; it reloads only on an ID change. */
void facepack_sync(const char *id);
/* Forget the cached sync state; the next sync reloads from disk. */
void facepack_reload(void);

/* Start the background JSON data fetcher used by package `data.url`. Call
 * once from the application after Wi-Fi/weather initialisation. */
void facepack_data_init(void);
bool facepack_data_last_ok(void);
uint32_t facepack_data_last_age_s(void);

/* Active package (only valid after a successful facepack_sync). */
bool facepack_active(void);
const char *facepack_active_id(void);
uint8_t facepack_active_kind(void);
uint16_t facepack_bg(void);
bool facepack_uses_external(void);

/* Draw the active package into the current 240x16 band. */
void facepack_draw(void);

/* Advance the active multi-page package according to each page's seconds.
 * Call once per main-loop iteration while the package is visible; returns
 * true when the visible page changed and a redraw is needed. */
bool facepack_pages_tick(void);

/* Scan JSON files in /storage/faces (name/id parsed from JSON, no built-ins). */
int facepack_list(facepack_entry_t *out, int max_items);

/* Validate an uploaded package and atomically install it to
 * /storage/faces/<id>.json. Fills out_id / out_name on success. */
bool facepack_install_json(const char *json, size_t len, char *out_id, size_t idcap,
                           char *out_name, size_t namecap, bool *out_miniapp,
                           uint8_t *out_kind, char *err, size_t errcap);

/* Delete an installed package. Built-in IDs are rejected. */
bool facepack_delete(const char *id);

/* Reject invalid / reserved IDs. */
bool facepack_valid_id(const char *id);

/* "clock", "app" or "weather". */
const char *facepack_kind_name(uint8_t kind);

#ifdef __cplusplus
}
#endif
