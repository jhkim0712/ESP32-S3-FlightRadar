// Flightradar24 API 클라이언트 (fr24_client.h). net_worker 태스크에서만 호출한다.
// 인증 헤더: Accept: application/json / Accept-Version: v1 / Authorization: Bearer <token>
// sandbox 는 같은 주소에 sandbox 토큰을 쓰고, 쿼리와 무관하게 고정 응답을 돌려준다.

#include "fr24_client.h"
#include "fr24_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "app_storage.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net.h"

#define HEADERS_FMT     "Accept: application/json\r\nAccept-Version: v1\r\nAuthorization: Bearer %s"
#define HEADERS_MAX     (64 + SETTINGS_FR24_TOKEN_MAX)
#define URL_MAX         256

static const char *TAG = "fr24";

// 민감한 버퍼를 지운 뒤 해제한다
static void wipe_free(char *p, size_t size)
{
    if (p) {
        memset(p, 0, size);
        free(p);
    }
}

// 공통 GET: 헤더 조립 → 요청 → 상태 확인. 성공(200)이면 *body 를 넘기고 호출자가 free.
static esp_err_t fr24_get(const char *url, char **body, int *http_status)
{
    *body = NULL;
    *http_status = 0;

    char *token = calloc(1, SETTINGS_FR24_TOKEN_MAX);
    char *headers = calloc(1, HEADERS_MAX);
    if (!token || !headers) {
        wipe_free(token, SETTINGS_FR24_TOKEN_MAX);
        wipe_free(headers, HEADERS_MAX);
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = settings_get_fr24_token(token, SETTINGS_FR24_TOKEN_MAX);
    if (err != ESP_OK || !token[0] || !settings_fr24_token_valid(token)) {
        wipe_free(token, SETTINGS_FR24_TOKEN_MAX);
        wipe_free(headers, HEADERS_MAX);
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(headers, HEADERS_MAX, HEADERS_FMT, token);
    wipe_free(token, SETTINGS_FR24_TOKEN_MAX);

    int64_t t0 = esp_timer_get_time();
    char *resp = NULL;
    size_t len = 0;
    err = http_get_alloc(url, headers, &resp, &len, http_status);
    wipe_free(headers, HEADERS_MAX);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GET %s: %s (%d ms)", url, esp_err_to_name(err), ms);
        return err;
    }
    if (*http_status != 200) {
        char detail[160];
        fr24_parse_error(resp, detail, sizeof(detail));   // 토큰은 응답에 들어 있지 않다
        ESP_LOGW(TAG, "GET %s: HTTP %d %s (%d ms)", url, *http_status, detail, ms);
        free(resp);
        return ESP_FAIL;
    }
    ESP_LOGD(TAG, "GET %s: %u bytes in %d ms", url, (unsigned)len, ms);
    *body = resp;
    return ESP_OK;
}

esp_err_t fr24_fetch_airport(const char *code, airport_t *out, int *http_status)
{
    char norm[5];
    if (!settings_normalize_airport(code, norm)) {
        *http_status = 0;
        return ESP_ERR_INVALID_ARG;
    }
    char url[URL_MAX];
    snprintf(url, sizeof(url), FR24_BASE_URL "/api/static/airports/%s/full", norm);
    char *body;
    esp_err_t err = fr24_get(url, &body, http_status);
    if (err != ESP_OK) {
        return err;
    }
    bool ok = fr24_parse_airport(body, out);
    free(body);
    if (!ok) {
        ESP_LOGW(TAG, "airport %s: bad response", norm);
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "airport %s: %s / %s (%.4f, %.4f), %d runway ends", norm, out->icao, out->name, out->lat,
             out->lon, out->runway_count);
    return ESP_OK;
}

esp_err_t fr24_fetch_positions(const geo_bounds_t *bounds, int limit, aircraft_snapshot_t *out, int *http_status)
{
    *http_status = 0;
    char b[64];
    if (!fr24_format_bounds(bounds, b, sizeof(b))) {
        ESP_LOGW(TAG, "invalid bounds");
        return ESP_ERR_INVALID_ARG;
    }
    if (limit < 1) limit = 1;
    if (limit > APP_MAX_AIRCRAFT) limit = APP_MAX_AIRCRAFT;
    char url[URL_MAX];
    snprintf(url, sizeof(url), FR24_BASE_URL "/api/live/flight-positions/full?bounds=%s&limit=%d", b, limit);

    char *body;
    esp_err_t err = fr24_get(url, &body, http_status);
    if (err != ESP_OK) {
        return err;
    }
    int in_response = 0;
    int n = fr24_parse_positions(body, out->items, APP_MAX_AIRCRAFT, &in_response);
    free(body);
    if (n < 0) {
        ESP_LOGW(TAG, "positions: bad response");
        return ESP_ERR_INVALID_RESPONSE;
    }
    out->count = n;
    time_t now = time(NULL);
    out->fetched_at = now > 1700000000 ? now : 0;   // 시간 동기화 전이면 0
    if (in_response != n) {
        ESP_LOGW(TAG, "positions: %d of %d entries usable", n, in_response);
    }
    return ESP_OK;
}

esp_err_t fr24_fetch_usage_24h(long *credits, int *http_status)
{
    char *body;
    esp_err_t err = fr24_get(FR24_BASE_URL "/api/usage?period=24h", &body, http_status);
    if (err != ESP_OK) {
        return err;
    }
    long requests = 0;
    bool ok = fr24_parse_usage(body, credits, &requests);
    free(body);
    if (!ok) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "usage 24h: %ld requests, %ld credits", requests, *credits);
    return ESP_OK;
}
