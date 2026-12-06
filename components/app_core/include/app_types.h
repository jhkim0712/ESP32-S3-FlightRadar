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
#define APP_MAX_RUNWAYS     24      // 활주로 끝(threshold) 수. 활주로 1개 = 양쪽 끝 2개

// 지도 영역 (소수 도). north > south, west/east 는 -180..180
typedef struct {
    double north, south, west, east;
} geo_bounds_t;

// 활주로 한쪽 끝 (예: 15L 과 33R 이 따로). 같은 활주로의 두 끝은 geo_runway_reciprocal 로 짝짓는다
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
    char      name[64];             // 영문 공항 이름 (OurAirports)
    char      city[40];
    char      country_code[3];      // ISO 3166-1 alpha-2
    double    lat, lon;
    int32_t   elevation_ft;
    int       runway_count;
    runway_t  runways[APP_MAX_RUNWAYS];
} airport_t;

// 항공기 한 대 (readsb / ADSBexchange v2 JSON 의 "ac" 항목)
typedef struct {
    char     hex[7];            // ICAO 24비트 주소 "71be12" (식별자, 소문자. TIS-B 의 "~" 는 뺌)
    char     callsign[9];       // "KAL123" (뒤 공백 제거, 없으면 "")
    char     operator_icao[4];  // 콜사인 앞 3글자가 영문이면 항공사 ICAO 코드로 본다 ("KAL")
    char     reg[12];           // 등록번호 "HL7782"
    char     type[5];           // ICAO 기종 "B77W"
    char     category[3];       // 방출기 분류 "A3" (C* = 지상 차량·장애물)
    char     squawk[5];         // "7700" (없으면 "")
    char     emergency[10];     // "none", "general", "lifeguard", "minfuel", "nordo", "unlawful", "downed"
    char     source[14];        // 위치 출처 "adsb_icao", "mlat", "tisb_icao" ...
    double   lat, lon;
    int32_t  alt_ft;            // 기압 고도 (없으면 GNSS 고도)
    bool     on_ground;
    bool     has_track;
    int16_t  gspeed_kt, track_deg, vspeed_fpm;   // track 0..359
    time_t   ts_utc;            // 위치를 받은 시각 (응답 시각 - seen_pos), 0 = 모름
} aircraft_t;

typedef struct {
    int        count;
    aircraft_t items[APP_MAX_AIRCRAFT];  // 요청 중심에서 가까운 순
    time_t     fetched_at;           // 응답 시각 (UTC epoch, 응답에 없고 시간 동기화 전이면 0)
} aircraft_snapshot_t;

// 항공기 데이터 소스 상태 (상태 표시줄·웹 상태 표시용)
typedef enum {
    API_STATE_IDLE = 0,            // 아직 요청 안 함 (Wi-Fi·공항 대기 등)
    API_STATE_OK,
    API_STATE_RATE_LIMITED,        // 429 → 지수 백오프
    API_STATE_DENIED,              // 401/403 → 백오프 (제공자가 키를 요구하게 되었거나 차단됨)
    API_STATE_BAD_REQUEST,         // 400/404 → 재시도 안 함 (설정/영역 변경 시 재개)
    API_STATE_SERVER_ERROR,        // 5xx → 백오프
    API_STATE_NET_ERROR,           // 통신 오류 → 백오프
    API_STATE_PARSE_ERROR,         // 응답 JSON 오류 → 백오프
    API_STATE_AIRPORT_NOT_FOUND,   // 공항 표에 없는 코드
    API_STATE_NO_AIRPORT_DB,       // 공항 표 파일(LittleFS)이 없음
} api_state_t;

// 폴링을 멈추는 이유 (UI 가 APP_EVT_REQ_PAUSE 로 알림, 비트 OR)
typedef enum {
    APP_PAUSE_SETTINGS   = 1 << 0,  // 기기 설정 화면이 열려 있음
    APP_PAUSE_SCREEN_OFF = 1 << 1,  // 화면 꺼짐 예약으로 백라이트 OFF
} app_pause_t;

typedef struct {
    api_state_t state;
    uint32_t     paused;             // app_pause_t 비트 (0 = 폴링 중)
    int          source;             // data_source_t
    int          last_http;          // 마지막 HTTP 상태 (0 = 통신 오류)
    time_t       last_attempt_at;    // 마지막 요청 시각 (UTC)
    time_t       last_ok_at;         // 마지막 항공기 갱신 성공 시각 (UTC, 0 = 없음)
    bool         stale;              // 마지막 데이터가 오래됨 (갱신 실패 중)
    int          retry_in_s;         // 다음 재시도까지 (백오프 중이면 > 0)
    int          in_range;           // 마지막 응답의 항공기 수 (표시 상한 적용 전)
    int          shown;              // 그중 스냅샷에 넣은 수 (가까운 순 max_aircraft 대)
    int          radius_nm;          // 마지막 요청 반경
} api_status_t;

#ifdef __cplusplus
}
#endif
