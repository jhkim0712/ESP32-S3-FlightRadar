// 서비스(생산자) ↔ UI(소비자) 사이의 공유 데이터 모델과 이벤트.
// 서비스 태스크는 app_state_set_*() 로 값을 쓰면 해당 *_UPDATED 이벤트가 자동 발행되고,
// UI 는 이벤트를 받아 LVGL 태스크에서 app_state_get_*() 스냅샷으로 화면을 갱신한다.
// 반대 방향(UI → 서비스) 요청도 이벤트로 보내 UI 가 서비스 구현에 의존하지 않게 한다.
// 스레드 안전성: 모든 함수는 어느 태스크에서나 호출할 수 있다 (내부 mutex).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_event.h"
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

ESP_EVENT_DECLARE_BASE(APP_EVENT);

typedef enum {
    // 서비스 → UI
    APP_EVT_WIFI_CONNECTED,      // IP 획득 (app_state_get_ip)
    APP_EVT_WIFI_DISCONNECTED,
    APP_EVT_WIFI_SCAN_DONE,      // app_state_get_wifi_scan()
    APP_EVT_TIME_SYNCED,
    APP_EVT_AIRPORT_UPDATED,     // app_state_get_airport()
    APP_EVT_AIRPORT_ERROR,       // data: int airport_db_result_t (1 = 표에 없음, 2 = 공항 표 파일 없음)
    APP_EVT_AIRCRAFT_UPDATED,    // 항공기 스냅샷 교체됨 → app_state_aircraft_lock()
    APP_EVT_API_STATUS,          // app_state_get_api_status()
    APP_EVT_TILE_READY,          // data: tile_ready_t (tile_cache.h)
    APP_EVT_TILE_FETCH_PENDING,  // 온라인 타일: tile_loader 의 받을 목록이 생김 → net_worker 가 tile_loader_next_fetch
    APP_EVT_OTA_AVAILABLE,       // data: ota_release_t (ota.h) → 팝업 (태그마다 한 번)
    APP_EVT_OTA_PROGRESS,        // data: int 0..100
    APP_EVT_OTA_DONE,            // data: esp_err_t

    // UI → 서비스
    APP_EVT_REQ_SET_AIRPORT,     // data: char[5] 공항 코드 (IATA/ICAO, NUL 종료). 성공하면 net_worker 가 설정에 저장
    APP_EVT_REQ_VIEW_CHANGED,    // data: geo_bounds_t 화면 영역 (+10% 여유). 이동이 끝나고 500ms 뒤 1회
    APP_EVT_REQ_REFRESH,         // 항공기 즉시 갱신
    APP_EVT_REQ_PAUSE,           // data: uint32_t app_pause_t 비트 (0 = 재개). 바뀔 때마다 UI 가 보냄
    APP_EVT_REQ_WIFI_SCAN,       // 설정 페이지의 Wi-Fi 스캔
    APP_EVT_REQ_TILES,           // data: 필요한 타일 목록 (3단계)
    APP_EVT_REQ_OTA_START,       // 팝업/웹에서 "업데이트" 선택 → net_worker 가 설치
    APP_EVT_REQ_OTA_CHECK,       // 웹의 [업데이트 확인] → net_worker 가 바로 확인
    APP_EVT_SETTINGS_CHANGED,    // 설정 저장됨 → 서비스가 settings_load() 로 다시 읽음
                                 // data: app_settings_src_t (없으면 기기 설정 페이지)
} app_event_id_t;

typedef enum {
    APP_SETTINGS_SRC_DEVICE = 0,   // 기기 설정 페이지
    APP_SETTINGS_SRC_WEB    = 1,   // 웹 설정 페이지 → UI 가 언어/공항을 적용하고 열린 설정 화면을 닫음
} app_settings_src_t;

#define APP_MAX_WIFI_AP 16

typedef struct {
    char   ssid[33];
    int8_t rssi;
    bool   secure;      // 비밀번호 필요
} wifi_ap_t;

typedef struct {
    int       count;
    wifi_ap_t aps[APP_MAX_WIFI_AP];     // 신호 세기 순, SSID 중복 제거
} wifi_scan_t;

esp_err_t app_state_init(void);   // 기본 이벤트 루프 생성 포함

// 이벤트 발행 헬퍼 (data 는 복사됨, 대기하지 않음)
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t size);

void app_state_set_wifi_scan(const wifi_scan_t *scan);   // APP_EVT_WIFI_SCAN_DONE 발행
void app_state_get_wifi_scan(wifi_scan_t *out);

void app_state_set_ip(const char *ip);                   // 이벤트 발행 안 함
void app_state_get_ip(char *out, size_t size);           // 연결 안 됨: ""

// ---- 공항 ----
void app_state_set_airport(const airport_t *a);          // APP_EVT_AIRPORT_UPDATED 발행
void app_state_get_airport(airport_t *out);              // 없으면 valid == false

// ---- 항공기 스냅샷 (더블 버퍼, PSRAM) ----
// 쓰기: net_worker 만. app_state_aircraft_back() 으로 뒤 버퍼를 받아 채운 뒤 publish 로 앞뒤를 바꾼다.
//       (UI 는 뒤 버퍼를 보지 않으므로 채우는 동안 잠금이 필요 없다)
// 읽기: lock 으로 앞 버퍼를 빌리고 짧게 읽은 뒤 unlock. 잠근 동안 publish 가 기다린다.
aircraft_snapshot_t       *app_state_aircraft_back(void);
void                       app_state_aircraft_publish(void);   // APP_EVT_AIRCRAFT_UPDATED 발행
const aircraft_snapshot_t *app_state_aircraft_lock(void);
void                       app_state_aircraft_unlock(void);

// ---- 항공기 데이터 소스 상태 ----
void app_state_set_api_status(const api_status_t *s);    // APP_EVT_API_STATUS 발행
void app_state_get_api_status(api_status_t *out);

#ifdef __cplusplus
}
#endif
