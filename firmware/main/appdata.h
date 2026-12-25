#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APPDATA_MAX_FIELDS 16
#define APPDATA_MAX_PER_SEND 10

/* Initialise the in-RAM external-data store (used by mini-apps). */
void appdata_init(void);

/* Parse and atomically apply a request body:
 *   {"ttl": 900, "values": {"temp": 22, "state": "ON"}}
 * ttl is seconds (10..86400), names [a-z0-9_]{1,8}, values <=24 bytes. */
bool appdata_accept_json(const char *json, size_t len, char *err, size_t errcap);

/* Current non-expired value of a field. */
bool appdata_get(const char *name, char *out, size_t cap);

/* JSON list for GET /api/apps/data: {"on":N,"f":[["name","value",ttl],...]}. */
int appdata_to_json(char *buf, size_t cap);

/* Number of currently valid fields (for diagnostics). */
int appdata_count(void);

#ifdef __cplusplus
}
#endif
