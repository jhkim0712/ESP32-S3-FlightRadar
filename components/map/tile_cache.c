// 지도 타일 LRU 캐시 (tile_cache.h). 칸마다 131KB 버퍼를 처음 쓸 때 PSRAM 에 잡고 계속 재사용한다.

#include "tile_cache.h"

#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

typedef enum {
    SLOT_EMPTY,
    SLOT_LOADING,
    SLOT_READY,
} slot_state_t;

typedef struct {
    tile_id_t    id;
    slot_state_t state;
    uint16_t     refs;
    uint32_t     used;      // LRU 순번 (클수록 최근)
    uint8_t     *px;
} slot_t;

static const char *TAG = "tile_cache";

static SemaphoreHandle_t s_lock;
static slot_t            s_slots[TILE_CACHE_SLOTS];
static uint32_t          s_clock;

esp_err_t tile_cache_init(void)
{
    if (s_lock) {
        return ESP_OK;
    }
    s_lock = xSemaphoreCreateMutex();
    return s_lock ? ESP_OK : ESP_ERR_NO_MEM;
}

static slot_t *find_ready(tile_id_t id)
{
    for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
        if (s_slots[i].state == SLOT_READY && tile_id_eq(s_slots[i].id, id)) {
            return &s_slots[i];
        }
    }
    return NULL;
}

const uint8_t *tile_cache_acquire(tile_id_t id)
{
    if (!s_lock) {
        return NULL;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    slot_t *s = find_ready(id);
    const uint8_t *px = NULL;
    if (s) {
        s->refs++;
        s->used = ++s_clock;
        px = s->px;
    }
    xSemaphoreGive(s_lock);
    return px;
}

void tile_cache_release(tile_id_t id)
{
    if (!s_lock) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    slot_t *s = find_ready(id);
    if (s && s->refs > 0) {
        s->refs--;
    } else {
        ESP_LOGW(TAG, "release of unused tile %u/%u/%u", id.z, id.x, id.y);
    }
    xSemaphoreGive(s_lock);
}

bool tile_cache_contains(tile_id_t id)
{
    if (!s_lock) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool found = find_ready(id) != NULL;
    xSemaphoreGive(s_lock);
    return found;
}

static bool in_list(tile_id_t id, const tile_id_t *list, int n)
{
    for (int i = 0; i < n; i++) {
        if (tile_id_eq(id, list[i])) {
            return true;
        }
    }
    return false;
}

uint8_t *tile_cache_begin_load(tile_id_t id, const tile_id_t *keep, int keep_n, int *slot)
{
    if (!s_lock) {
        return NULL;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int pick = -1;
    for (int i = 0; i < TILE_CACHE_SLOTS && pick < 0; i++) {
        if (s_slots[i].state == SLOT_EMPTY) {
            pick = i;
        }
    }
    if (pick < 0) {
        // 참조 중이 아니고 지금 필요하지도 않은 타일 중 가장 오래 안 쓴 것
        for (int i = 0; i < TILE_CACHE_SLOTS; i++) {
            const slot_t *s = &s_slots[i];
            if (s->state == SLOT_READY && s->refs == 0 && !in_list(s->id, keep, keep_n) &&
                (pick < 0 || s->used < s_slots[pick].used)) {
                pick = i;
            }
        }
    }
    uint8_t *px = NULL;
    if (pick >= 0) {
        slot_t *s = &s_slots[pick];
        if (!s->px) {
            s->px = heap_caps_malloc(TILE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        if (s->px) {
            s->id = id;
            s->state = SLOT_LOADING;   // 읽는 동안에는 acquire 되지 않는다
            s->refs = 0;
            px = s->px;
            *slot = pick;
        } else {
            ESP_LOGW(TAG, "no PSRAM for tile slot %d", pick);
        }
    }
    xSemaphoreGive(s_lock);
    return px;
}

void tile_cache_end_load(int slot, bool ok)
{
    if (!s_lock || slot < 0 || slot >= TILE_CACHE_SLOTS) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    slot_t *s = &s_slots[slot];
    if (s->state == SLOT_LOADING) {
        s->state = ok ? SLOT_READY : SLOT_EMPTY;   // 버퍼는 남겨 두고 다음에 재사용
        s->used = ++s_clock;
    }
    xSemaphoreGive(s_lock);
}
