// 온라인 지도 타일 HTTPS 요청 (CONFIG_APP_MAP_ONLINE_TILES). 서비스는 LVGL 을 모른다.
// 같은 서버에 연속해서 받으므로 연결(TLS 세션)을 열어 둔 채 재사용한다. 다른 HTTPS 요청(ADS-B, OTA) 전에는
// 반드시 tile_fetch_close 로 닫아 TLS 세션이 동시에 하나만 있게 한다.
//
// 스레드 안전성: net_worker 태스크에서만 호출한다.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "tile_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int      status;                 // HTTP 상태 코드 (통신 실패면 0)
    uint8_t *body;                   // 200 일 때 PNG (PSRAM, 호출자가 free 또는 tile_loader_fetch_done 으로 넘김)
    size_t   len;
    uint32_t max_age_s;              // 캐시 기한: Cache-Control max-age 와 7일 중 긴 쪽
    char     etag[TILE_ETAG_MAX];    // 응답 ETag (없으면 요청에 쓴 것)
} tile_fetch_result_t;

// 타일 하나를 받는다. ESP_OK 는 "응답을 받았음"이며 상태 코드는 res->status 로 확인한다.
esp_err_t tile_fetch_get(const tile_fetch_item_t *item, tile_fetch_result_t *res);

// 열어 둔 연결을 닫는다 (열려 있지 않으면 아무것도 안 함)
void tile_fetch_close(void);

#ifdef __cplusplus
}
#endif
