// SD 카드 → PSRAM 타일 캐시로 타일을 읽는 태스크 (core 1, 낮은 우선순위).
// APP_EVT_REQ_TILES(tile_request_t) 를 받아 캐시에 없는 타일을 순서대로 읽고, 한 장마다 APP_EVT_TILE_READY 를 보낸다.
// 새 요청이 오면 아직 읽지 않은 이전 요청은 버린다 (화면에서 벗어난 타일).
//
// 온라인 타일 (CONFIG_APP_MAP_ONLINE_TILES, 기본 꺼짐):
//   화면에 보이는 타일 중 SD 에 없는 것, 또는 이전에 받아 둔 타일 중 캐시 기한({y}.meta)이 지난 것을
//   "받을 목록"에 넣고 APP_EVT_TILE_FETCH_PENDING 을 보낸다. 목록은 새 요청이 올 때마다 다시 만든다
//   (화면을 벗어난 타일은 받지 않는다). net_worker 가 tile_loader_next_fetch 로 하나씩 꺼내 HTTPS 로 받고
//   tile_loader_fetch_done 으로 돌려주면, 이 태스크가 PNG 를 디코딩해 SD 에 .bin + .meta 로 저장하고 캐시에 넣는다.
//   PC 에서 만든 타일(.meta 없음)은 다시 받지 않는다.
//
// 스레드 안전성: tile_loader_start 는 부팅 때 main 에서 1회. 나머지 함수는 start 이후 어느 태스크에서나.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "tile_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TILE_ETAG_MAX   48      // 이보다 긴 ETag 는 저장하지 않는다 (조건부 요청 없이 다시 받음)

// 받을 타일 하나. etag 가 비어 있지 않으면 If-None-Match 로 보낸다 (기한이 지난 타일)
typedef struct {
    tile_id_t id;
    char      etag[TILE_ETAG_MAX];
} tile_fetch_item_t;

// sd_root: SD 카드 마운트 경로 ("/sdcard"). NULL 이면 SD 없이 시작 (모든 타일 없음 → 격자, 온라인 타일도 꺼짐).
// 타일 폴더가 없어도 실패하지 않는다 (온라인 타일이 켜져 있으면 만든다). 지도 저작권 문구를 여기서 정한다.
esp_err_t tile_loader_start(const char *sd_root);

// SD 에 tiles 폴더가 있는지
bool tile_loader_has_tiles(void);

// 지도 저작권 표기 (tiles/attribution.txt 첫 줄, 없으면 CONFIG_APP_MAP_ATTRIBUTION). 항상 화면에 표시한다.
// 온라인 타일이 켜져 있으면 CONFIG_APP_MAP_ONLINE_ATTRIBUTION 이 들어 있도록 덧붙인다.
const char *tile_loader_attribution(void);

// 온라인 타일을 쓸 수 있는지 (Kconfig 로 켜져 있고 SD 카드가 있음)
bool tile_loader_online(void);

// net_worker 용: 받을 목록의 맨 앞 항목을 꺼낸다 (없으면 false). 꺼낸 항목은 fetch_done 을 반드시 호출한다.
bool tile_loader_next_fetch(tile_fetch_item_t *out);

// net_worker 용: 받은 결과. png 의 소유권이 넘어온다 (heap_caps_malloc/malloc 한 버퍼, NULL 가능).
//   http_status 200: png 를 디코딩해 저장, 304: 저장된 타일을 그대로 두고 기한만 갱신, 그 밖: 실패 (아무것도 안 함).
//   max_age_s: 캐시 기한 (초), etag: 새 ETag (없으면 요청에 쓴 것을 그대로 넘긴다)
void tile_loader_fetch_done(tile_id_t id, int http_status, uint8_t *png, size_t len,
                            uint32_t max_age_s, const char *etag);

#ifdef __cplusplus
}
#endif
