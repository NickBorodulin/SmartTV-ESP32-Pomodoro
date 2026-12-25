#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_MOUNT_POINT "/storage"
#define STORAGE_HTML_PATH   "/storage/index.html"
#define STORAGE_QR_PATH     "/storage/qr_setup.bin"
#define STORAGE_FACES_DIR   "/storage/faces"

/* Mount LittleFS on the data partition. If the filesystem is not formatted
 * yet (first boot after an OTA from v0.1.0), format it and seed the default
 * HTML and setup QR from the bootstrap copies in the application. */
bool storage_init(void);

bool storage_is_ok(void);

#ifdef __cplusplus
}
#endif
