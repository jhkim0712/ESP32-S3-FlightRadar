// 공개 ADS-B 집계 API 클라이언트 (adsb.fi open data / adsb.lol). 키 없이 쓰며, 응답은 readsb JSON.
// LVGL·app_state 를 모른다.
// 스레드 안전성: HTTPS 를 열므로 net_worker 태스크에서만 호출한다 (TLS 세션 1개 원칙).
#pragma once

#include "esp_err.h"
#include "app_storage.h"
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// 제공자 표시 이름 ("adsb.fi") 과 화면에 항상 표시할 출처 문구 (adsb.fi 이용 조건: 출처와 홈페이지 링크 표기)
const char *adsb_source_name(data_source_t src);
const char *adsb_source_attribution(data_source_t src);

// 중심 (lat, lon) 에서 radius_nm 해리 안의 항공기를 받아 filter 를 적용하고 가까운 순으로 out 에 채운다.
// 반환
//   ESP_OK                    HTTP 200 + 파싱 성공 (*in_range = 필터 통과 수, 표시 상한 적용 전)
//   ESP_ERR_INVALID_ARG       좌표·반경 오류 (요청 안 함)
//   ESP_ERR_INVALID_RESPONSE  HTTP 200 이지만 JSON 이 잘못됨
//   ESP_FAIL                  HTTP 200 이 아님 → *http_status 확인 (400/403/404/429/5xx)
//   그 밖의 오류              통신 오류 (*http_status = 0)
esp_err_t adsb_fetch(data_source_t src, double lat, double lon, int radius_nm, const geo_bounds_t *bounds, int max,
                     aircraft_snapshot_t *out, int *in_range, int *http_status);

#ifdef __cplusplus
}
#endif
