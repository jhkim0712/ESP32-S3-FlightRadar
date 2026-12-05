// Flightradar24 공식 API 클라이언트: URL·인증 헤더를 만들어 http_get_alloc 으로 요청하고 fr24_parse 로 해석한다.
// LVGL·app_state 를 모른다. 토큰은 요청할 때마다 NVS 에서 읽어 쓰고 지우며, 로그에는 남기지 않는다.
// 스레드 안전성: HTTPS 를 열므로 net_worker 태스크에서만 호출한다 (TLS 세션 1개 원칙).
#pragma once

#include "esp_err.h"
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FR24_BASE_URL   "https://fr24api.flightradar24.com"

// 모든 함수의 반환값
//   ESP_OK                    HTTP 200 + 파싱 성공
//   ESP_ERR_INVALID_STATE     토큰 없음 (요청하지 않음, *http_status = 0)
//   ESP_ERR_INVALID_RESPONSE  HTTP 200 이지만 JSON 이 잘못됨
//   ESP_FAIL                  HTTP 200 이 아님 → *http_status 확인 (400/401/402/404/429/5xx)
//   그 밖의 오류              통신 오류 (*http_status = 0)
// http_status 는 NULL 이면 안 된다.

// GET /api/static/airports/{code}/full (요청 1회 50 크레딧 → 결과는 호출자가 NVS 에 캐시)
esp_err_t fr24_fetch_airport(const char *code, airport_t *out, int *http_status);

// GET /api/live/flight-positions/full?bounds=...&limit=... → out->items / count / fetched_at
// 크레딧: 반환된 항공기 1대당 8, 빈 응답 1.
esp_err_t fr24_fetch_positions(const geo_bounds_t *bounds, int limit, aircraft_snapshot_t *out, int *http_status);

// GET /api/usage?period=24h → 최근 24시간 사용 크레딧 합계
esp_err_t fr24_fetch_usage_24h(long *credits, int *http_status);

#ifdef __cplusplus
}
#endif
