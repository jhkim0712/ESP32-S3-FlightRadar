// 온라인 지도 타일 요청 (tile_fetch.h). esp_http_client 하나를 열어 두고 URL 만 바꿔 가며 재사용한다.
//
// 타일 서버 이용 정책(OpenStreetMap 기준)에 맞추는 부분:
//   - 앱을 알 수 있는 고유한 User-Agent (라이브러리 기본값이나 브라우저 흉내 금지). 사용자 정보는 넣지 않는다.
//   - 캐시: Cache-Control max-age 와 7일 중 긴 기간 동안 다시 받지 않고, 기한이 지나면 If-None-Match 로 확인한다.
//   - 요청은 net_worker 가 화면에 보이는 타일만 하나씩 보낸다 (미리 받기 없음).

#include "tile_fetch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sdkconfig.h"

#ifdef CONFIG_APP_MAP_ONLINE_TILES

#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

#define FETCH_TIMEOUT_MS    15000
#define BODY_INIT           (32 * 1024)
#define BODY_MAX            (256 * 1024)     // 256x256 PNG 타일은 보통 10–60KB
#define MIN_MAX_AGE_S       (7u * 24 * 3600)
#define MAX_MAX_AGE_S       (365u * 24 * 3600)
#define URL_MAX             160
#define UA_MAX              128

static const char *TAG = "tile_fetch";

typedef struct {
    uint8_t *buf;
    size_t   len, cap;
    bool     too_big;
    uint32_t max_age_s;
    char     etag[TILE_ETAG_MAX];
} fetch_ctx_t;

static esp_http_client_handle_t s_client;
static fetch_ctx_t              s_ctx;
static char                     s_ua[UA_MAX];

static bool append(fetch_ctx_t *c, const void *data, size_t n)
{
    if (c->len + n > BODY_MAX) {
        c->too_big = true;
        return false;
    }
    if (c->len + n > c->cap) {
        size_t cap = c->cap ? c->cap : BODY_INIT;
        while (cap < c->len + n) {
            cap *= 2;
        }
        cap = cap > BODY_MAX ? BODY_MAX : cap;
        // realloc 은 힙 잠금 안에서 복사해 화면이 깨질 수 있으므로 새로 잡아 밖에서 복사한다 (http_util.c 참고)
        uint8_t *p = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) {
            c->too_big = true;
            return false;
        }
        if (c->buf) {
            memcpy(p, c->buf, c->len);
            free(c->buf);
        }
        c->buf = p;
        c->cap = cap;
    }
    memcpy(c->buf + c->len, data, n);
    c->len += n;
    return true;
}

static esp_err_t on_http(esp_http_client_event_t *evt)
{
    fetch_ctx_t *c = evt->user_data;
    switch (evt->event_id) {
    case HTTP_EVENT_ON_HEADER:
        if (strcasecmp(evt->header_key, "Cache-Control") == 0) {
            const char *m = strstr(evt->header_value, "max-age=");
            if (m) {
                unsigned long v = strtoul(m + 8, NULL, 10);
                c->max_age_s = v > MAX_MAX_AGE_S ? MAX_MAX_AGE_S : (uint32_t)v;
            }
        } else if (strcasecmp(evt->header_key, "ETag") == 0) {
            if (strlen(evt->header_value) < sizeof(c->etag)) {
                strlcpy(c->etag, evt->header_value, sizeof(c->etag));
            }
        }
        break;
    case HTTP_EVENT_ON_DATA:
        // 리다이렉트·오류 응답의 본문은 버린다
        if (esp_http_client_get_status_code(evt->client) == 200 && !c->too_big) {
            append(c, evt->data, (size_t)evt->data_len);
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

static bool format_url(char *out, size_t size, tile_id_t id)
{
    const char *t = CONFIG_APP_MAP_ONLINE_URL;
    size_t o = 0;
    while (*t) {
        unsigned v = 0;
        bool sub = true;
        if (strncmp(t, "{z}", 3) == 0) {
            v = id.z;
        } else if (strncmp(t, "{x}", 3) == 0) {
            v = id.x;
        } else if (strncmp(t, "{y}", 3) == 0) {
            v = id.y;
        } else {
            sub = false;
        }
        if (sub) {
            int n = snprintf(out + o, size - o, "%u", v);
            if (n < 0 || (size_t)n >= size - o) {
                return false;
            }
            o += (size_t)n;
            t += 3;
        } else {
            if (o + 1 >= size) {
                return false;
            }
            out[o++] = *t++;
        }
    }
    out[o] = '\0';
    return true;
}

void tile_fetch_close(void)
{
    if (s_client) {
        esp_http_client_cleanup(s_client);   // 연결도 닫는다
        s_client = NULL;
    }
}

esp_err_t tile_fetch_get(const tile_fetch_item_t *item, tile_fetch_result_t *res)
{
    memset(res, 0, sizeof(*res));
    char url[URL_MAX];
    ESP_RETURN_ON_FALSE(format_url(url, sizeof(url), item->id), ESP_ERR_INVALID_SIZE, TAG, "URL too long");

    if (!s_ua[0]) {
        // 고유하고 바뀌지 않는 User-Agent: 앱 이름/버전 + 프로젝트 주소 (기기·사용자 정보 없음)
        snprintf(s_ua, sizeof(s_ua), "ESP32-FlightRadar/%s (+https://github.com/%s/%s)",
                 esp_app_get_description()->version, CONFIG_APP_OTA_GITHUB_OWNER, CONFIG_APP_OTA_GITHUB_REPO);
    }
    esp_err_t err = ESP_FAIL;
    // 열어 둔 연결을 서버가 그사이 닫았을 수 있으므로, 재사용한 연결이 실패하면 새 연결로 한 번 더
    for (int attempt = 0; attempt < 2; attempt++) {
        bool reused = s_client != NULL;
        free(s_ctx.buf);
        memset(&s_ctx, 0, sizeof(s_ctx));
        if (!s_client) {
            const esp_http_client_config_t cfg = {
                .url = url,
                .timeout_ms = FETCH_TIMEOUT_MS,
                .crt_bundle_attach = esp_crt_bundle_attach,
                .user_agent = s_ua,
                .buffer_size = 2048,
                .buffer_size_tx = 1024,
                .max_redirection_count = 3,
                .event_handler = on_http,
                .user_data = &s_ctx,
            };
            s_client = esp_http_client_init(&cfg);
            ESP_RETURN_ON_FALSE(s_client, ESP_FAIL, TAG, "client init");
        } else {
            esp_http_client_set_url(s_client, url);
        }
        if (item->etag[0]) {
            esp_http_client_set_header(s_client, "If-None-Match", item->etag);
        } else {
            esp_http_client_delete_header(s_client, "If-None-Match");
        }
        err = esp_http_client_perform(s_client);
        if (err == ESP_OK || !reused) {
            break;
        }
        tile_fetch_close();
    }

    res->status = err == ESP_OK ? esp_http_client_get_status_code(s_client) : 0;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: %s", url, esp_err_to_name(err));
        tile_fetch_close();   // 다음 요청은 새로 연결
    } else if (res->status == 200 && (s_ctx.too_big || !s_ctx.buf)) {
        ESP_LOGW(TAG, "%s: body %s", url, s_ctx.too_big ? "too large" : "empty");
        res->status = 0;
        err = ESP_ERR_INVALID_SIZE;
    } else if (res->status != 200 && res->status != 304) {
        ESP_LOGW(TAG, "%s: HTTP %d", url, res->status);
    }
    if (err == ESP_OK && res->status == 200) {
        res->body = s_ctx.buf;
        res->len = s_ctx.len;
        s_ctx.buf = NULL;
    }
    free(s_ctx.buf);
    s_ctx.buf = NULL;
    res->max_age_s = s_ctx.max_age_s > MIN_MAX_AGE_S ? s_ctx.max_age_s : MIN_MAX_AGE_S;
    strlcpy(res->etag, s_ctx.etag[0] ? s_ctx.etag : item->etag, sizeof(res->etag));
    return err;
}

#else   // 온라인 타일 꺼짐

esp_err_t tile_fetch_get(const tile_fetch_item_t *item, tile_fetch_result_t *res)
{
    (void)item;
    memset(res, 0, sizeof(*res));
    return ESP_ERR_NOT_SUPPORTED;
}

void tile_fetch_close(void)
{
}

#endif
