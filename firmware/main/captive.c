#include "captive.h"

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "captive";

/* Answer every A question with 192.168.4.1. This is enough for the captive
 * portal probes of Android, iOS and Windows. Other query types get an empty
 * NOERROR answer so the client retries / continues with A. */
static int build_dns_response(const uint8_t *req, int req_len,
                              uint8_t *out, int out_cap)
{
    if (req_len < 12 || out_cap < 512) return 0;
    if (req[2] & 0x80) return 0; /* a response, not a query */
    if (((req[4] << 8) | req[5]) != 1) return 0; /* one question expected */

    int pos = 12;
    while (pos < req_len && req[pos] != 0) {
        if (req[pos] & 0xC0) return 0; /* no compressed names in questions */
        int len = req[pos];
        if (len > 63 || pos + 1 + len > req_len) return 0;
        pos += 1 + len;
    }
    if (pos + 5 > req_len) return 0;
    pos++; /* terminating zero of QNAME */
    uint16_t qtype = (uint16_t)((req[pos] << 8) | req[pos + 1]);
    uint16_t qclass = (uint16_t)((req[pos + 2] << 8) | req[pos + 3]);
    int qend = pos + 4;
    bool answer = (qclass == 1 && (qtype == 1 || qtype == 255));
    if (qend > out_cap || (answer && qend + 16 > out_cap)) return 0;

    memcpy(out, req, 12);
    out[2] = (uint8_t)(0x84 | (req[2] & 0x01)); /* QR=1, AA=1, copy RD */
    out[3] = 0x80;                               /* RA=1, NOERROR */
    out[4] = 0x00;
    out[5] = 0x01; /* QDCOUNT=1 */
    out[6] = 0x00;
    out[7] = answer ? 0x01 : 0x00; /* ANCOUNT */
    out[8] = out[9] = out[10] = out[11] = 0;

    memcpy(out + 12, req + 12, (size_t)(qend - 12));
    int o = qend;
    if (answer) {
        /* name pointer 0xC00C -> the question's QNAME */
        out[o++] = 0xC0;
        out[o++] = 0x0C;
        out[o++] = 0x00;
        out[o++] = 0x01; /* type A */
        out[o++] = 0x00;
        out[o++] = 0x01; /* class IN */
        out[o++] = 0x00;
        out[o++] = 0x00;
        out[o++] = 0x00;
        out[o++] = 0x3C; /* TTL 60 s */
        out[o++] = 0x00;
        out[o++] = 0x04; /* RDLENGTH */
        out[o++] = 192;
        out[o++] = 168;
        out[o++] = 4;
        out[o++] = 1;
    }
    return o;
}

static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket() failed");
        vTaskDelete(NULL);
        return;
    }
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind udp/53 failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive DNS started on udp/53 -> 192.168.4.1");

    uint8_t req[512];
    uint8_t resp[512];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fromlen = sizeof(from);
        int n = recvfrom(sock, req, sizeof(req), 0,
                         (struct sockaddr *)&from, &fromlen);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        int rlen = build_dns_response(req, n, resp, sizeof(resp));
        if (rlen > 0) {
            sendto(sock, resp, (size_t)rlen, 0,
                   (struct sockaddr *)&from, fromlen);
        }
    }
}

void captive_portal_start(void)
{
    if (xTaskCreate(dns_task, "captive_dns", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to create captive DNS task");
    }
}
