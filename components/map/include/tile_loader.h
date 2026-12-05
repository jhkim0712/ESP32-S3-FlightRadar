// SD 카드 → PSRAM 타일 캐시로 타일을 읽는 태스크 (core 1, 낮은 우선순위).
// APP_EVT_REQ_TILES(tile_request_t) 를 받아 캐시에 없는 타일을 순서대로 읽고, 한 장마다 APP_EVT_TILE_READY 를 보낸다.
// 새 요청이 오면 아직 읽지 않은 이전 요청은 버린다 (화면에서 벗어난 타일).
// 스레드 안전성: tile_loader_start 는 부팅 때 main 에서 1회. 나머지 조회 함수는 start 이후 어느 태스크에서나.
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// sd_root: SD 카드 마운트 경로 ("/sdcard"). NULL 이면 SD 없이 시작 (모든 타일 없음 → 격자).
// 타일 폴더가 없어도 실패하지 않는다. 지도 저작권 문구(tiles/attribution.txt)를 여기서 읽는다.
esp_err_t tile_loader_start(const char *sd_root);

// SD 에 tiles 폴더가 있는지
bool tile_loader_has_tiles(void);

// 지도 저작권 표기 (tiles/attribution.txt 첫 줄, 없으면 CONFIG_APP_MAP_ATTRIBUTION). 항상 화면에 표시한다.
const char *tile_loader_attribution(void);

#ifdef __cplusplus
}
#endif
