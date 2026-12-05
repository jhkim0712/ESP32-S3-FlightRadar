// 지도 타일 LRU 캐시 (PSRAM, 최대 TILE_CACHE_SLOTS 장) + 타일 요청/완료 이벤트 데이터.
// 타일 = 256x256 RGB565 리틀엔디언 raw (131,072 바이트), SD 카드 /sdcard/tiles/{z}/{x}/{y}.bin
//
// 스레드 안전성: 모든 함수는 내부 mutex 로 보호되며 어느 태스크에서나 호출할 수 있다.
//   - UI(LVGL 태스크): acquire → 화면에 표시 → 더 이상 그리지 않으면 release.
//     acquire 한 타일(참조 수 > 0)은 내보내지 않으므로, 그리는 중에 픽셀이 바뀌지 않는다.
//   - tile_loader 태스크만 begin_load / end_load 를 호출한다.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TILE_PX             256
#define TILE_BYTES          (TILE_PX * TILE_PX * 2)
#define TILE_CACHE_SLOTS    24      // 약 3MB. 화면에 보이는 타일은 최대 15장
#define TILE_REQ_MAX        24

typedef struct {
    uint8_t  z;
    uint16_t x, y;
} tile_id_t;

static inline bool tile_id_eq(tile_id_t a, tile_id_t b)
{
    return a.z == b.z && a.x == b.x && a.y == b.y;
}

// APP_EVT_REQ_TILES 데이터: 지금 화면에 필요한 타일 (가까운 것부터). 새 요청이 오면 이전 요청은 취소된다.
typedef struct {
    uint8_t   count;
    tile_id_t ids[TILE_REQ_MAX];
} tile_request_t;

// APP_EVT_TILE_READY 데이터
typedef struct {
    tile_id_t id;
    bool      found;    // false: SD 에 파일이 없거나 읽기 실패 (격자로 표시)
} tile_ready_t;

esp_err_t tile_cache_init(void);

// 캐시에 있으면 참조 수를 올리고 픽셀 포인터를 돌려준다 (없으면 NULL). 반드시 release 와 짝을 맞춘다.
const uint8_t *tile_cache_acquire(tile_id_t id);
void           tile_cache_release(tile_id_t id);
bool           tile_cache_contains(tile_id_t id);

// tile_loader 전용: id 를 읽어 넣을 칸을 잡는다. keep 목록(지금 필요한 타일)과 참조 중인 타일은 내보내지 않는다.
// 빈 칸이 없으면 NULL. 성공하면 end_load 를 반드시 호출한다.
uint8_t *tile_cache_begin_load(tile_id_t id, const tile_id_t *keep, int keep_n, int *slot);
void     tile_cache_end_load(int slot, bool ok);

#ifdef __cplusplus
}
#endif
