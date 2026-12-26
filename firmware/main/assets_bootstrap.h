#pragma once

#ifdef __cplusplus
extern "C" {
#endif

extern const char bootstrap_index_html[];
extern const unsigned int bootstrap_index_html_len;
extern const unsigned char bootstrap_qr_setup[];
extern const unsigned int bootstrap_qr_setup_len;

typedef struct {
    const char *name;
    const char *json;
    unsigned int len;
} bootstrap_face_t;
extern const bootstrap_face_t bootstrap_faces[];
extern const unsigned int bootstrap_faces_count;

typedef struct {
    const char *id;
    const unsigned char *zip;
    unsigned int len;
} bootstrap_theme_t;
extern const bootstrap_theme_t bootstrap_themes[];
extern const unsigned int bootstrap_themes_count;

#ifdef __cplusplus
}
#endif
