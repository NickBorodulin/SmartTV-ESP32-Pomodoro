/* Host-only parser check for facepack JSON (not part of the ESP-IDF build). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../../main/facepack.c"

pomo_settings_t g_settings;
bool appdata_get(const char *name, char *out, size_t cap)
{ (void)name; (void)out; (void)cap; return false; }
void pomodoro_week(pomo_day_t out[7]) { memset(out, 0, sizeof(pomo_day_t) * 7); }
void pomodoro_snapshot(pomo_snapshot_t *out) { memset(out, 0, sizeof(*out)); }
void display_fill_rect(int x, int y, int w, int h, uint16_t c)
{ (void)x; (void)y; (void)w; (void)h; (void)c; }
int display_text_width_6x8(const char *t, int scale)
{ (void)t; (void)scale; return 0; }
void display_draw_text_6x8(int x, int y, const char *t, int scale, uint16_t c)
{ (void)x; (void)y; (void)t; (void)scale; (void)c; }
bool weather_get(weather_info_t *out) { (void)out; return false; }
float weather_display_temp(float c) { return c; }
const char *weather_describe(int code) { (void)code; return ""; }
const char *weather_unit_symbol(void) { return ""; }
bool weather_rain_expected(void) { return false; }
bool wifi_is_connected(void) { return false; }
bool wifi_get_ip(char *out, size_t len)
{ if (len) out[0] = '\0'; return false; }
void wifi_get_ssid(char *out, size_t len) { if (len) out[0] = '\0'; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, uint32_t t) { (void)s; (void)t; return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return 1; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *n, uint32_t st, void *a,
                       int p, TaskHandle_t *o)
{ (void)fn; (void)n; (void)st; (void)a; (void)p; if (o) *o = NULL; return 1; }
void xTaskNotifyGive(TaskHandle_t t) { (void)t; }
uint32_t ulTaskNotifyTake(BaseType_t c, uint32_t t) { (void)c; (void)t; return 0; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{ (void)c; return NULL; }
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v)
{ (void)c; (void)k; (void)v; return 0; }
int esp_http_client_open(esp_http_client_handle_t c, int n) { (void)c; (void)n; return -1; }
int esp_http_client_fetch_headers(esp_http_client_handle_t c) { (void)c; return 0; }
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n)
{ (void)c; (void)b; (void)n; return -1; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { (void)c; return 0; }
int esp_http_client_close(esp_http_client_handle_t c) { (void)c; return 0; }
int esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c; return 0; }
esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return 0; }
int64_t esp_timer_get_time(void) { return 0; }

static void path_tests(void)
{
    static char body[] =
        "{\"balance\":123.45,\"account\":{\"currency\":\"RUB\"},"
        "\"tx\":[{\"name\":\"A\",\"amount\":10},{\"name\":\"B\",\"amount\":20}]}";
    static jsmntok_t toks[128];
    jsmn_parser p;
    jsmn_init(&p);
    int n = jsmn_parse(&p, body, strlen(body), toks, 128);
    s_data_body = body;
    s_data_toks = toks;
    s_data_ntok = n;
    s_data_lock = (SemaphoreHandle_t)1;
    char out[64];
    bool ok = fp_json_get("balance", out, sizeof(out)) && strcmp(out, "123.45") == 0;
    ok = ok && fp_json_get("account.currency", out, sizeof(out)) && strcmp(out, "RUB") == 0;
    ok = ok && fp_json_get("tx[1].name", out, sizeof(out)) && strcmp(out, "B") == 0;
    ok = ok && fp_json_array_count("tx") == 2;
    ok = ok && !fp_json_get("tx[2].name", out, sizeof(out));
    printf("JSON path tests: %s\n", ok ? "OK" : "FAIL");
    if (!ok) exit(1);

    static const char *table_src =
        "{\"format\":1,\"id\":\"t-test\",\"name\":\"T\","
        "\"data\":{\"url\":\"https://example.com/account\",\"token\":\"tok\",\"refresh\":60},"
        "\"layers\":[{\"type\":\"table\",\"path\":\"tx\",\"x\":10,\"y\":20,"
        "\"rows\":2,\"row_height\":22,\"size\":2,\"text\":\"{r.name} {json.account.currency}\"}]}";
    facepack_t fpk;
    char err[128] = "";
    bool parsed = fp_parse(table_src, strlen(table_src), &fpk, err, sizeof(err));
    bool tok_ok = parsed && fpk.data_url[0] && strcmp(fpk.data_token, "tok") == 0 &&
                  fpk.data_refresh_s == 60 && fpk.uses_external &&
                  fpk.kind == FACEPACK_KIND_APP &&
                  fpk.n_layers == 1 && fpk.layers[0].type == FP_TABLE &&
                  fpk.layers[0].rows == 2 && fpk.layers[0].row_h == 22;
    char ex[128] = "";
    struct tm tm0;
    pomo_snapshot_t snap0;
    memset(&tm0, 0, sizeof(tm0));
    memset(&snap0, 0, sizeof(snap0));
    if (tok_ok) expand_text(fpk.layers[0].text, ex, sizeof(ex), &tm0, false, &snap0, "tx[1]");
    tok_ok = tok_ok && strcmp(ex, "B RUB") == 0;
    printf("table/data parse tests: %s (err=%s out=%s)\n", tok_ok ? "OK" : "FAIL", err, ex);
    if (!tok_ok) exit(1);
}

static void generic_select_test(void)
{
    static const char *src =
        "{\"telemetry\":[{\"tag\":\"temp\",\"sensor\":\"CPU\",\"reading\":\"41.5\"},"
        "{\"tag\":\"volt\",\"sensor\":\"PSU\",\"reading\":\"12.1\"},"
        "{\"tag\":\"temp\",\"sensor\":\"GPU\",\"reading\":\"55.0\"}]}";
    fp_select_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    snprintf(cfg.into, sizeof(cfg.into), "metrics");
    cfg.n_match = 1;
    snprintf(cfg.match_key[0], sizeof(cfg.match_key[0]), "tag");
    snprintf(cfg.match_val[0], sizeof(cfg.match_val[0]), "temp");
    cfg.n_fields = 2;
    snprintf(cfg.field_src[0], sizeof(cfg.field_src[0]), "sensor");
    snprintf(cfg.field_dst[0], sizeof(cfg.field_dst[0]), "name");
    snprintf(cfg.field_src[1], sizeof(cfg.field_src[1]), "reading");
    snprintf(cfg.field_dst[1], sizeof(cfg.field_dst[1]), "value");
    fp_sel_parser_t *p = calloc(1, sizeof(*p));
    bool ok = p && sel_begin(p, &cfg, 1);
    for (const char *s = src; ok && *s; ++s) ok = sel_feed_char(p, *s);
    int out_len = 0;
    char *out = ok ? sel_build_result(p, &out_len) : NULL;
    ok = ok && p->sp == 0 && !p->in_str && p->matched[0] == 2 && out != NULL;
    static const char *want =
        "{\"metrics\":[{\"name\":\"CPU\",\"value\":\"41.5\"},"
        "{\"name\":\"GPU\",\"value\":\"55.0\"}]}";
    ok = ok && strcmp(out, want) == 0;
    printf("generic select (different schema) tests: %s (matched=%d)\n",
           ok ? "OK" : "FAIL", p && p->ncfg ? p->matched[0] : -1);
    free(out);
    sel_free(p);
    free(p);
    if (!ok) exit(1);
}

static bool select_tests(const char *path, const facepack_t *pk)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *raw = malloc((size_t)len + 1);
    if (!raw) { fclose(f); return false; }
    fread(raw, 1, (size_t)len, f);
    raw[len] = '\0';
    fclose(f);

    fp_sel_parser_t *sp = calloc(1, sizeof(*sp));
    bool ok = sp && sel_begin(sp, pk->select, pk->n_select);
    for (long i = 0; ok && i < len; ++i) ok = sel_feed_char(sp, raw[i]);
    int total = 0;
    for (int i = 0; sp && i < pk->n_select; ++i) total += sp->matched[i];
    ok = ok && sp->sp == 0 && !sp->in_str && total == 11;
    int compact_len = 0;
    char *compact = ok ? sel_build_result(sp, &compact_len) : NULL;
    ok = ok && compact != NULL;
    if (ok) {
        jsmntok_t *toks = calloc(FP_DATA_TOKENS, sizeof(*toks));
        if (!toks) ok = false;
        else {
            jsmn_parser jp;
            jsmn_init(&jp);
            int n = jsmn_parse(&jp, compact, (size_t)compact_len, toks, FP_DATA_TOKENS);
            ok = n > 0;
            s_data_body = compact;
            s_data_toks = toks;
            s_data_ntok = n;
            s_data_lock = (SemaphoreHandle_t)1;
            char nm[80] = "", v[80] = "";
            ok = ok && fp_json_array_count("motherboard") == 3;
            ok = ok && fp_json_array_count("ssd") == 3;
            ok = ok && fp_json_array_count("cpu") == 1;
            ok = ok && fp_json_array_count("gpu") == 2;
            ok = ok && fp_json_array_count("hdd") == 2;
            ok = ok && fp_json_get("motherboard[0].group", nm, sizeof(nm)) &&
                 strcmp(nm, "MSI X470 GAMING PLUS MAX (MS-7B79)") == 0;
            ok = ok && fp_json_get("motherboard[2].name", nm, sizeof(nm)) &&
                 strcmp(nm, "Temperature #5") == 0;
            ok = ok && fp_json_get("hdd[1].group", nm, sizeof(nm)) &&
                 strcmp(nm, "WDC WD7501AALS-00J7B0") == 0;
            ok = ok && fp_json_get("ssd[0].name", nm, sizeof(nm)) &&
                 strcmp(nm, "Composite Temperature") == 0;
            ok = ok && fp_json_get("ssd[2].id", v, sizeof(v)) &&
                 strcmp(v, "/nvme/2/temperature/3") == 0;
            ok = ok && fp_json_get("cpu[0].name", nm, sizeof(nm)) &&
                 strcmp(nm, "Core (Tctl/Tdie)") == 0;
            ok = ok && fp_json_get("gpu[0].name", nm, sizeof(nm)) &&
                 strcmp(nm, "GPU Core") == 0;
            ok = ok && fp_json_get("gpu[1].name", nm, sizeof(nm)) &&
                 strcmp(nm, "GPU Memory Junction") == 0;
            ok = ok && fp_json_get("motherboard[0].value", v, sizeof(v)) &&
                 strstr(v, "°C") != NULL;
            ok = ok && fp_json_get("hdd[1].group", nm, sizeof(nm));
            printf("multi-select stream tests: %s (records=%d, compact=%d bytes, hdd1=%s, value=%s)\n",
                   ok ? "OK" : "FAIL", total, compact_len, nm, v);
            free(toks);
            s_data_toks = NULL;
            s_data_body = NULL;
        }
    } else {
        printf("multi-select stream tests: FAIL (records=%d)\n", total);
    }
    free(compact);
    sel_free(sp);
    free(sp);
    free(raw);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: facepack_check file.json\n"); return 2; }
    path_tests();
    generic_select_test();
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)len + 1);
    if (!buf) return 2;
    fread(buf, 1, (size_t)len, f);
    buf[len] = '\0';
    fclose(f);
    facepack_t *p = calloc(1, sizeof(*p));
    if (!p) return 2;
    char err[128] = "";
    bool ok = fp_parse(buf, (size_t)len, p, err, sizeof(err));
    printf("%s: %s", argv[1], ok ? "OK" : "FAIL");
    if (ok) printf(" id=%s kind=%s name=%s layers=%u pages=%u selects=%u external=%d", p->id,
                   facepack_kind_name(p->kind), p->name,
                   (unsigned)p->n_layers, (unsigned)p->n_pages,
                   (unsigned)p->n_select, (int)p->uses_external);
    else printf(" error=%s", err);
    printf("\n");
    if (ok && p->n_pages != 2) ok = false;
    if (ok && (!p->n_pages || p->pages[0].seconds != 10 || p->pages[1].seconds != 10)) ok = false;
    if (ok) printf("pages: %u / %u layers, %u / %u seconds\n",
                   (unsigned)p->pages[0].count, (unsigned)p->pages[1].count,
                   (unsigned)p->pages[0].seconds, (unsigned)p->pages[1].seconds);
    if (ok && argc >= 3) ok = select_tests(argv[2], p);
    free(p);
    free(buf);
    return ok ? 0 : 1;
}
