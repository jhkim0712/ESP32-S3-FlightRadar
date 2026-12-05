// 타일 읽기 태스크 (tile_loader.h). SD 카드 /sdcard/tiles/{z}/{x}/{y}.bin → tile_cache.
//
// SD(SPI) 드라이버는 PSRAM 버퍼에 직접 DMA 하지 못해 512바이트씩 나눠 읽게 되므로, 내부 RAM 의 작은 DMA 버퍼로
// 여러 섹터씩 읽은 뒤 PSRAM 타일 버퍼로 복사한다.

#include "tile_loader.h"
#include "tile_cache.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "app_state.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TASK_STACK      4096
#define TASK_PRIO       2
#define TASK_CORE       1
#define CHUNK           4096        // 내부 RAM DMA 버퍼 (8 섹터)
#define MISS_MAX        64          // 없는 타일 기억 (같은 파일을 반복해서 찾지 않도록)
#define PATH_MAX_LEN    64
#define ATTR_MAX        96

static const char *TAG = "tile_loader";

static TaskHandle_t   s_task;
static portMUX_TYPE   s_mux = portMUX_INITIALIZER_UNLOCKED;
static tile_request_t s_pending;          // s_mux
static bool           s_has_pending;      // s_mux
static char           s_root[24];
static bool           s_has_tiles;
static char           s_attr[ATTR_MAX] = CONFIG_APP_MAP_ATTRIBUTION;

static tile_id_t      s_miss[MISS_MAX];   // loader 태스크만 사용
static int            s_miss_n, s_miss_next;

bool tile_loader_has_tiles(void)
{
    return s_has_tiles;
}

const char *tile_loader_attribution(void)
{
    return s_attr;
}

static bool is_missing(tile_id_t id)
{
    for (int i = 0; i < s_miss_n; i++) {
        if (tile_id_eq(s_miss[i], id)) {
            return true;
        }
    }
    return false;
}

static void remember_missing(tile_id_t id)
{
    s_miss[s_miss_next] = id;
    s_miss_next = (s_miss_next + 1) % MISS_MAX;
    if (s_miss_n < MISS_MAX) {
        s_miss_n++;
    }
}

static bool read_tile(tile_id_t id, uint8_t *dst, uint8_t *chunk)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/tiles/%u/%u/%u.bin", s_root, id.z, id.x, id.y);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);   // stdio 버퍼를 거치지 않고 chunk 로 바로 읽는다
    size_t got = 0;
    while (got < TILE_BYTES) {
        size_t want = TILE_BYTES - got < CHUNK ? TILE_BYTES - got : CHUNK;
        size_t n = fread(chunk, 1, want, f);
        if (n == 0) {
            break;
        }
        memcpy(dst + got, chunk, n);
        got += n;
    }
    fclose(f);
    if (got != TILE_BYTES) {
        ESP_LOGW(TAG, "%s: %u bytes (expected %u)", path, (unsigned)got, (unsigned)TILE_BYTES);
        return false;
    }
    return true;
}

static void on_app_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id != APP_EVT_REQ_TILES || !data || !s_task) {
        return;
    }
    taskENTER_CRITICAL(&s_mux);
    memcpy(&s_pending, data, sizeof(s_pending));
    if (s_pending.count > TILE_REQ_MAX) {
        s_pending.count = TILE_REQ_MAX;
    }
    s_has_pending = true;
    taskEXIT_CRITICAL(&s_mux);
    xTaskNotifyGive(s_task);
}

static void loader_task(void *arg)
{
    uint8_t *chunk = heap_caps_malloc(CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    configASSERT(chunk);
    tile_request_t *req = heap_caps_malloc(sizeof(*req), MALLOC_CAP_SPIRAM);   // 스택을 아낀다
    configASSERT(req);
    unsigned loaded = 0;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        taskENTER_CRITICAL(&s_mux);
        bool have = s_has_pending;
        if (have) {
            *req = s_pending;
            s_has_pending = false;
        }
        taskEXIT_CRITICAL(&s_mux);
        if (!have) {
            continue;
        }

        for (int i = 0; i < req->count; i++) {
            if (s_has_pending) {
                xTaskNotifyGive(s_task);   // 더 새로운 요청 → 남은 타일은 버리고 다시 시작
                break;
            }
            tile_id_t id = req->ids[i];
            if (tile_cache_contains(id) || is_missing(id)) {
                continue;
            }
            tile_ready_t ready = { .id = id, .found = false };
            int slot = -1;
            uint8_t *dst = s_has_tiles ? tile_cache_begin_load(id, req->ids, req->count, &slot) : NULL;
            if (dst) {
                int64_t t0 = esp_timer_get_time();
                ready.found = read_tile(id, dst, chunk);
                tile_cache_end_load(slot, ready.found);
                if (ready.found && ++loaded == 1) {
                    ESP_LOGI(TAG, "first tile %u/%u/%u in %d ms, stack left %u", id.z, id.x, id.y,
                             (int)((esp_timer_get_time() - t0) / 1000), (unsigned)uxTaskGetStackHighWaterMark(NULL));
                }
            } else if (s_has_tiles) {
                continue;   // 캐시가 모두 쓰는 중: 다음 요청 때 다시
            }
            if (!ready.found) {
                remember_missing(id);
            }
            app_event_post(APP_EVT_TILE_READY, &ready, sizeof(ready));
        }
    }
}

static void read_attribution(void)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/tiles/attribution.txt", s_root);
    FILE *f = fopen(path, "r");
    if (!f) {
        return;
    }
    char line[ATTR_MAX];
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0]) {
            strlcpy(s_attr, line, sizeof(s_attr));
        }
    }
    fclose(f);
}

esp_err_t tile_loader_start(const char *sd_root)
{
    ESP_RETURN_ON_ERROR(tile_cache_init(), TAG, "cache");
    if (sd_root) {
        strlcpy(s_root, sd_root, sizeof(s_root));
        char path[PATH_MAX_LEN];
        snprintf(path, sizeof(path), "%s/tiles", s_root);
        struct stat st;
        s_has_tiles = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
        if (s_has_tiles) {
            read_attribution();
        }
    }
    ESP_LOGI(TAG, "map tiles %s, attribution \"%s\"", s_has_tiles ? "found" : "not found (grid only)", s_attr);

    BaseType_t ok = xTaskCreatePinnedToCore(loader_task, "tile_loader", TASK_STACK, NULL, TASK_PRIO, &s_task, TASK_CORE);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    return esp_event_handler_register(APP_EVENT, APP_EVT_REQ_TILES, on_app_event, NULL);
}
