#include "storage.h"
#include "assets_bootstrap.h"
#include "theme.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_littlefs.h"
#include "esp_log.h"

static const char *TAG = "storage";
static bool s_ok;

#define STORAGE_PARTITION_LABEL "spiffs"
#define STORAGE_ASSET_VERSION "0.14.0"
#define STORAGE_VERSION_PATH STORAGE_MOUNT_POINT "/assets.version"

static bool path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && st.st_size > 0;
}

static bool write_file(const char *path, const void *data, size_t len)
{
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s.part", path);

    FILE *f = fopen(tmp, "wb");
    if (!f) {
        ESP_LOGE(TAG, "cannot open %s for writing", tmp);
        return false;
    }
    size_t n = fwrite(data, 1, len, f);
    int close_rc = fclose(f);
    if (n != len || close_rc != 0) {
        ESP_LOGE(TAG, "short write to %s: %u/%u", tmp, (unsigned)n, (unsigned)len);
        remove(tmp);
        return false;
    }

    /* rename() over an existing file is supported by littlefs VFS; if the
     * target exists and cannot be replaced, remove it first. */
    if (rename(tmp, path) != 0) {
        remove(path);
        if (rename(tmp, path) != 0) {
            ESP_LOGE(TAG, "rename %s -> %s failed", tmp, path);
            remove(tmp);
            return false;
        }
    }
    return true;
}

static bool asset_version_matches(void)
{
    FILE *f = fopen(STORAGE_VERSION_PATH, "rb");
    if (!f) return false;
    char buf[32];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    size_t want = strlen(STORAGE_ASSET_VERSION);
    return n == want && memcmp(buf, STORAGE_ASSET_VERSION, want) == 0;
}

static void seed_assets(void)
{
    if (asset_version_matches() &&
        path_exists(STORAGE_HTML_PATH) &&
        path_exists(STORAGE_QR_PATH)) {
        return;
    }

    /* Assets changed with this app (HTML, QR picture, ...): replace the
     * copies in LittleFS with the embedded bootstrap ones and only then
     * update the version marker. On failure the next boot retries. */
    ESP_LOGI(TAG, "writing asset bundle version %s", STORAGE_ASSET_VERSION);
    bool ok = true;
    ESP_LOGI(TAG, "seeding %s (%u bytes)", STORAGE_HTML_PATH,
             bootstrap_index_html_len);
    if (!write_file(STORAGE_HTML_PATH, bootstrap_index_html,
                    bootstrap_index_html_len)) {
        ESP_LOGE(TAG, "could not seed HTML");
        ok = false;
    }
    ESP_LOGI(TAG, "seeding %s (%u bytes)", STORAGE_QR_PATH,
             bootstrap_qr_setup_len);
    if (!write_file(STORAGE_QR_PATH, bootstrap_qr_setup,
                    bootstrap_qr_setup_len)) {
        ESP_LOGE(TAG, "could not seed QR image");
        ok = false;
    }
    for (unsigned i = 0; i < bootstrap_faces_count; ++i) {
        char path[128];
        snprintf(path, sizeof(path), "%s/%s.json", STORAGE_FACES_DIR,
                 bootstrap_faces[i].name);
        /* Faces are user-editable (temps.json in particular).  Never replace
         * an existing installed copy during an asset update; seed only a
         * missing fallback. */
        if (path_exists(path)) continue;
        if (!write_file(path, bootstrap_faces[i].json, bootstrap_faces[i].len)) {
            ESP_LOGE(TAG, "could not seed %s", path);
            ok = false;
        }
    }
    /* Factory themes live as ordinary files in LittleFS.  Seed them as
     * normal theme ZIPs (the same installer used by the web UI).  Never
     * overwrite an already installed theme with the same id. */
    theme_ensure_dir();
    for (unsigned i = 0; i < bootstrap_themes_count; ++i) {
        char dir[96], path[128];
        snprintf(dir, sizeof(dir), "%s/%s", THEME_DIR, bootstrap_themes[i].id);
        struct stat st;
        if (stat(dir, &st) == 0) continue;
        snprintf(path, sizeof(path), "%s/_seed_%s.zip", THEME_DIR,
                 bootstrap_themes[i].id);
        if (!write_file(path, bootstrap_themes[i].zip, bootstrap_themes[i].len)) {
            ESP_LOGE(TAG, "could not write factory theme %s", bootstrap_themes[i].id);
            ok = false;
            continue;
        }
        char id[THEME_ID_MAX], name[THEME_NAME_MAX], err[96];
        if (!theme_install_zip(path, id, sizeof(id), name, sizeof(name),
                               err, sizeof(err))) {
            ESP_LOGE(TAG, "could not install factory theme %s: %s",
                     bootstrap_themes[i].id, err);
            ok = false;
        }
        remove(path);
    }
    if (ok && !write_file(STORAGE_VERSION_PATH, STORAGE_ASSET_VERSION,
                          strlen(STORAGE_ASSET_VERSION))) {
        ESP_LOGE(TAG, "could not write asset version marker");
    }
}

bool storage_init(void)
{
    s_ok = false;

    esp_vfs_littlefs_conf_t conf = {
        .base_path = STORAGE_MOUNT_POINT,
        .partition_label = STORAGE_PARTITION_LABEL,
        .format_if_mount_failed = true,
        .read_only = false,
        .grow_on_mount = true,
    };

    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "littlefs register/mount failed: %s", esp_err_to_name(err));
        return false;
    }
    /* Installed JSON faces/miniapps live here. Existing files are kept. */
    mkdir(STORAGE_FACES_DIR, 0755);

    size_t total = 0, used = 0;
    if (esp_littlefs_info(STORAGE_PARTITION_LABEL, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "littlefs mounted at %s: %u / %u bytes used",
                 STORAGE_MOUNT_POINT, (unsigned)used, (unsigned)total);
    }

    seed_assets();

    s_ok = path_exists(STORAGE_HTML_PATH) && path_exists(STORAGE_QR_PATH);
    if (!s_ok) {
        ESP_LOGE(TAG, "storage mounted but required files are missing");
    }
    return s_ok;
}

bool storage_is_ok(void)
{
    return s_ok;
}
