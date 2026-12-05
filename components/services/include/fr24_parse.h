// Flightradar24 API 응답 파서와 요청 문자열 도우미. 순수 C (cJSON + libc) 라 하드웨어 없이 테스트한다 (test/).
// 사양: https://fr24api.flightradar24.com/documentation/Flightradar24-API.yaml (OpenAPI 3.1, v1)
// 스레드 안전성: 전역 상태가 없어 어느 태스크에서나 호출할 수 있다 (cJSON 할당 훅은 호출자가 정한다).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FR24_CREDITS_PER_AIRCRAFT_FULL  8   // live flight-positions full, 반환된 항공기 1대당
#define FR24_CREDITS_EMPTY_RESPONSE     1   // 결과가 없을 때
#define FR24_CREDITS_AIRPORT_FULL       50  // static airports full, 요청 1회당

// ISO 8601 UTC 시각 → time_t (TZ 영향 없음). "2024-10-10T08:08:12Z", 소수 초, "+09:00" 오프셋 허용.
bool fr24_parse_iso8601(const char *s, time_t *out);

// 날짜 → epoch (timegm 대체, 1970..2099 범위 검사는 호출자 몫)
time_t fr24_days_to_epoch(int year, int month, int day, int hour, int min, int sec);

// bounds 쿼리 값 "north,south,west,east" (소수 3자리). 범위를 벗어나거나 north <= south 면 false.
bool fr24_format_bounds(const geo_bounds_t *b, char *out, size_t size);

// 중심 좌표와 Web Mercator 줌, 화면 크기(px)로 보이는 영역 + margin(0.1 = 10%)을 구한다.
// 지도(3단계)가 생기기 전 기본 영역과, 지도가 아직 영역을 알려 주지 않았을 때 쓴다.
geo_bounds_t fr24_bounds_around(double lat, double lon, int zoom, int width_px, int height_px, double margin);

// GET /api/static/airports/{code}/full 응답 → airport_t. 필수 필드(lat, lon, icao 또는 iata) 가 없으면 false.
bool fr24_parse_airport(const char *json, airport_t *out);

// GET /api/live/flight-positions/full 응답 → items[0..max). 반환: 넣은 항공기 수, JSON 오류면 -1.
// fr24_id/lat/lon 이 없는 항목은 건너뛴다. *in_response 에 응답에 있던 항목 수(건너뛴 것 포함)를 넣는다 (NULL 가능).
int fr24_parse_positions(const char *json, aircraft_t *items, int max, int *in_response);

// GET /api/usage 응답 → credits/request 합계. JSON 오류면 false.
bool fr24_parse_usage(const char *json, long *credits, long *requests);

// 오류 응답 {"message": ..., "details": ...} → "message: details" (로그용). 없으면 "".
void fr24_parse_error(const char *json, char *out, size_t size);

#ifdef __cplusplus
}
#endif
