// 서비스·UI·테스트가 함께 쓰는 데이터 타입. ESP-IDF 헤더에 의존하지 않는다 (호스트/단위 테스트에서도 컴파일).
// 크기는 모두 고정이다 (API 응답 필드 길이를 믿지 않고 잘라서 복사한다).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MAX_AIRCRAFT    150     // 1회 응답에서 받는 최대 항공기 수 (설정 max_aircraft 상한과 같게)
#define APP_MAX_RUNWAYS     16      // 활주로 끝(threshold) 수. 활주로 1개 = 양쪽 끝 2개

// 지도 영역 (소수 도). north > south, west/east 는 -180..180
typedef struct {
    double north, south, west, east;
} geo_bounds_t;

// 활주로 한쪽 끝. API 는 끝마다 항목을 하나씩 준다 (예: 15L 과 33R 이 따로)
typedef struct {
    char    designator[5];          // "33R"
    int16_t heading_deg;
    int32_t length_ft;
    double  thr_lat, thr_lon;       // 활주로 끝(threshold) 좌표
} runway_t;

typedef struct {
    bool      valid;
    char      iata[4];              // "ICN" (없으면 "")
    char      icao[5];              // "RKSI"
    char      name[64];             // 영문 공항 이름
    char      city[40];
    char      country_code[3];      // ISO 3166-1 alpha-2
    char      country_name[40];
    char      tz_name[40];
    int32_t   tz_offset_s;          // UTC 와의 차이 (초)
    double    lat, lon;
    int32_t   elevation_ft;
    int       runway_count;
    runway_t  runways[APP_MAX_RUNWAYS];
} airport_t;

typedef struct {
    char     fr24_id[12];
    char     flight[10], callsign[10], hex[8], type[6], reg[12];
    char     operating_as[4], painted_as[4], orig_iata[4], dest_iata[4], orig_icao[5], dest_icao[5];
    char     squawk[5], source[12];
    double   lat, lon;
    int32_t  alt_ft;
    int16_t  gspeed_kt, track_deg, vspeed_fpm;   // track 0..359 (API 는 0 을 "모름"으로도 씀)
    time_t   ts_utc, eta_utc;                     // 0 = 없음
} aircraft_t;

typedef struct {
    int        count;
    aircraft_t items[APP_MAX_AIRCRAFT];
    time_t     fetched_at;           // 받은 시각 (UTC epoch, 시간 동기화 전이면 0)
} aircraft_snapshot_t;

// FR24 API 상태 (상태 표시줄·웹 상태 표시용)
typedef enum {
    FR24_STATE_IDLE = 0,            // 아직 요청 안 함 (Wi-Fi 대기 등)
    FR24_STATE_OK,
    FR24_STATE_NO_TOKEN,            // 토큰 미설정 → 폴링 안 함
    FR24_STATE_BAD_TOKEN,           // 401 → 폴링 중지 (설정 변경 시 재개)
    FR24_STATE_NO_CREDITS,          // 402 → 폴링 중지 (다음 날 또는 설정 변경 시 재개)
    FR24_STATE_RATE_LIMITED,        // 429 → 지수 백오프
    FR24_STATE_BAD_REQUEST,         // 400 → 재시도 안 함 (설정/영역 변경 시 재개)
    FR24_STATE_AIRPORT_NOT_FOUND,   // 공항 조회 404
    FR24_STATE_SERVER_ERROR,        // 5xx → 백오프
    FR24_STATE_NET_ERROR,           // 통신 오류 → 백오프
    FR24_STATE_PARSE_ERROR,         // 응답 JSON 오류 → 백오프
} fr24_state_t;

typedef struct {
    fr24_state_t state;
    int          last_http;          // 마지막 HTTP 상태 (0 = 통신 오류)
    time_t       last_attempt_at;    // 마지막 요청 시각 (UTC)
    time_t       last_ok_at;         // 마지막 항공기 갱신 성공 시각 (UTC, 0 = 없음)
    bool         stale;              // 마지막 데이터가 오래됨 (갱신 실패 중)
    int          retry_in_s;         // 다음 재시도까지 (백오프 중이면 > 0)
    int32_t      credits_24h;        // 최근 24시간 사용 크레딧 (/api/usage, -1 = 모름)
    int32_t      last_poll_credits;  // 마지막 폴링 예상 크레딧 (항공기 수 x 8, 빈 응답 1)
    bool         sandbox;
} api_status_t;

#ifdef __cplusplus
}
#endif
