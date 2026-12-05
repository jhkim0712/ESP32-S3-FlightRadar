// 네트워크 서비스: 공항 표 조회, 공개 ADS-B API 항공기 조회, GitHub OTA 확인/설치를 net_worker 태스크 하나에서
// 직렬로 처리해 동시 TLS 세션 수를 1개로 제한한다. 결과는 app_state + APP_EVENT 로만 알린다 (UI 를 모름).
#pragma once

#include "esp_err.h"
#include "app_state.h"

#ifdef __cplusplus
extern "C" {
#endif

// net_worker 태스크 시작 (core 0). app_state_init(), wifi_mgr_start() 이후 app_main 에서 한 번 호출.
esp_err_t net_worker_start(void);

#ifdef __cplusplus
}
#endif
