// 타일 읽기 태스크 (tile_loader.h). SD 카드 /sdcard/tiles/{z}/{x}/{y}.bin → tile_cache.
//
// SD(SPI) 드라이버는 PSRAM 버퍼에 직접 DMA 하지 못해 512바이트씩 나눠 읽게 되므로, 내부 RAM 의 작은 DMA 버퍼로
// 여러 섹터씩 읽은 뒤 PSRAM 타일 버퍼로 복사한다. 쓰기(온라인 타일 저장)도 같은 버퍼를 거친다.
//
// 온라인 타일의 캐시 정보는 타일 옆 {y}.meta 에 한 줄로 둔다: "<만료 유닉스 시각> <ETag 또는 ->".

#include "tile_loader.h"
#include "tile_cache.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "app_state.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "png_tile.h"
#include "sdkconfig.h"

#ifdef CONFIG_APP_MAP_ONLINE_TILES
#define ONLINE          1
#define TASK_STACK      6144        // PNG 저장(FATFS 쓰기·이름 바꾸기)까지
#else
#define ONLINE          0
#define TASK_STACK      4096
#endif
#ifdef CONFIG_APP_MAP_ONLINE_DARKEN
#define DARKEN          true
#else
#define DARKEN          false
#endif
#define TASK_PRIO       2
#define TASK_CORE       1
#define CHUNK           4096        // 내부 RAM DMA 버퍼 (8 섹터)
#define MISS_MAX        64          // 없는 타일 기억 (같은 파일을 반복해서 찾지 않도록)
#define PATH_MAX_LEN    64
#define ATTR_MAX        160
#define DONE_QUEUE_LEN  2
#define TIME_VALID      1700000000  // 이보다 앞선 시각이면 아직 SNTP 동기화 전

static const char *TAG = "tile_loader";

typedef struct {
    tile_id_t id;
    int       status;
    uint8_t  *png;
    size_t    len;
    uint32_t  max_age_s;
    char      etag[TILE_ETAG_MAX];
} fetch_msg_t;

static TaskHandle_t   s_task;
static portMUX_TYPE   s_mux = portMUX_INITIALIZER_UNLOCKED;
static tile_request_t s_pending;          // s_mux
static bool           s_has_pending;      // s_mux
static char           s_root[24];
static bool           s_has_tiles;
static bool           s_online;
static char           s_attr[ATTR_MAX] = CONFIG_APP_MAP_ATTRIBUTION;

static tile_id_t      s_miss[MISS_MAX];   // loader 태스크만 사용
static int            s_miss_n, s_miss_next;

// 온라인 타일: 받을 목록과 지금 받는 중인 타일 (s_mux)
static tile_fetch_item_t s_fetch[TILE_REQ_MAX];
static int               s_fetch_n;
static tile_id_t         s_inflight;
static bool              s_has_inflight;
static QueueHandle_t     s_done_q;

bool tile_loader_has_tiles(void)
{
    return s_has_tiles;
}

const char *tile_loader_attribution(void)
{
    return s_attr;
}

bool tile_loader_online(void)
{
    return s_online;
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

static void forget_missing(tile_id_t id)
{
    for (int i = 0; i < s_miss_n; i++) {
        if (tile_id_eq(s_miss[i], id)) {
            s_miss[i] = (tile_id_t){ .z = 0xFF };   // 쓰지 않는 값 (줌은 최대 12)
        }
    }
}

static void tile_path(char *out, size_t size, tile_id_t id, const char *ext)
{
    snprintf(out, size, "%s/tiles/%u/%u/%u.%s", s_root, id.z, id.x, id.y, ext);
}

static bool read_tile(tile_id_t id, uint8_t *dst, uint8_t *chunk)
{
    char path[PATH_MAX_LEN];
    tile_path(path, sizeof(path), id, "bin");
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

// ---- 온라인 타일 ----

// {y}.meta 를 읽는다. 없으면 false (PC 에서 만든 타일)
static bool read_meta(tile_id_t id, int64_t *expires, char *etag)
{
    char path[PATH_MAX_LEN];
    tile_path(path, sizeof(path), id, "meta");
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    char line[24 + TILE_ETAG_MAX];
    bool ok = false;
    if (fgets(line, sizeof(line), f)) {
        char *end = NULL;
        long long t = strtoll(line, &end, 10);
        if (end != line) {
            *expires = t;
            while (*end == ' ') {
                end++;
            }
            end[strcspn(end, "\r\n")] = '\0';
            strlcpy(etag, strcmp(end, "-") == 0 ? "" : end, TILE_ETAG_MAX);
            ok = true;
        }
    }
    fclose(f);
    return ok;
}

static void write_meta(tile_id_t id, int64_t expires, const char *etag)
{
    char path[PATH_MAX_LEN];
    tile_path(path, sizeof(path), id, "meta");
    FILE *f = fopen(path, "w");
    if (!f) {
        ESP_LOGW(TAG, "%s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "%lld %s\n", (long long)expires, etag && etag[0] ? etag : "-");
    fclose(f);
}

static void make_dir(const char *path)
{
    if (mkdir(path, 0775) != 0 && errno != EEXIST) {
        ESP_LOGW(TAG, "mkdir %s: %s", path, strerror(errno));
    }
}

// 디코딩한 타일을 SD 에 저장한다. 임시 파일에 쓴 뒤 이름을 바꿔, 쓰는 중에 꺼져도 반쪽 타일이 남지 않게 한다
static bool write_tile(tile_id_t id, const uint8_t *px, uint8_t *chunk)
{
    char path[PATH_MAX_LEN], tmp[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/tiles/%u", s_root, id.z);
    make_dir(path);
    snprintf(path, sizeof(path), "%s/tiles/%u/%u", s_root, id.z, id.x);
    make_dir(path);

    tile_path(tmp, sizeof(tmp), id, "tmp");
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        ESP_LOGW(TAG, "%s: %s", tmp, strerror(errno));
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);
    size_t put = 0;
    while (put < TILE_BYTES) {
        size_t n = TILE_BYTES - put < CHUNK ? TILE_BYTES - put : CHUNK;
        memcpy(chunk, px + put, n);
        if (fwrite(chunk, 1, n, f) != n) {
            break;
        }
        put += n;
    }
    bool ok = fclose(f) == 0 && put == TILE_BYTES;
    tile_path(path, sizeof(path), id, "bin");
    if (ok) {
        unlink(path);   // FAT 의 rename 은 대상이 있으면 실패한다
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        ESP_LOGW(TAG, "write %s failed", path);
        unlink(tmp);
    }
    return ok;
}

static bool time_valid(void)
{
    return time(NULL) > TIME_VALID;
}

// SD 에 있는 타일이 다시 받을 때가 되었는지 (온라인으로 받은 타일만, 시각을 알 때만)
static bool needs_refresh(tile_id_t id, char *etag)
{
    int64_t expires;
    return time_valid() && read_meta(id, &expires, etag) && expires <= time(NULL);
}

static bool fetch_in_list(const tile_fetch_item_t *list, int n, tile_id_t id)
{
    for (int i = 0; i < n; i++) {
        if (tile_id_eq(list[i].id, id)) {
            return true;
        }
    }
    return false;
}

static void fetch_add(tile_fetch_item_t *list, int *n, tile_id_t id, const char *etag)
{
    if (*n >= TILE_REQ_MAX || fetch_in_list(list, *n, id)) {
        return;
    }
    list[*n].id = id;
    strlcpy(list[*n].etag, etag ? etag : "", TILE_ETAG_MAX);
    (*n)++;
}

// 새로 만든 받을 목록으로 바꾼다 (받는 중인 타일은 빼고). 받을 것이 있으면 net_worker 에 알린다
static void fetch_publish(const tile_fetch_item_t *list, int n)
{
    int kept = 0;
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < n; i++) {
        if (!(s_has_inflight && tile_id_eq(list[i].id, s_inflight))) {
            s_fetch[kept++] = list[i];
        }
    }
    s_fetch_n = kept;
    taskEXIT_CRITICAL(&s_mux);
    if (kept > 0) {
        app_event_post(APP_EVT_TILE_FETCH_PENDING, NULL, 0);
    }
}

bool tile_loader_next_fetch(tile_fetch_item_t *out)
{
    bool have = false;
    taskENTER_CRITICAL(&s_mux);
    if (s_fetch_n > 0) {
        *out = s_fetch[0];
        memmove(&s_fetch[0], &s_fetch[1], sizeof(s_fetch[0]) * (size_t)(s_fetch_n - 1));
        s_fetch_n--;
        s_inflight = out->id;
        s_has_inflight = true;
        have = true;
    }
    taskEXIT_CRITICAL(&s_mux);
    return have;
}

static void clear_inflight(tile_id_t id)
{
    taskENTER_CRITICAL(&s_mux);
    if (s_has_inflight && tile_id_eq(s_inflight, id)) {
        s_has_inflight = false;
    }
    taskEXIT_CRITICAL(&s_mux);
}

void tile_loader_fetch_done(tile_id_t id, int http_status, uint8_t *png, size_t len,
                            uint32_t max_age_s, const char *etag)
{
    fetch_msg_t msg = { .id = id, .status = http_status, .png = png, .len = len, .max_age_s = max_age_s };
    strlcpy(msg.etag, etag ? etag : "", sizeof(msg.etag));
    if (!s_done_q || xQueueSend(s_done_q, &msg, pdMS_TO_TICKS(2000)) != pdTRUE) {
        free(png);
        clear_inflight(id);
        return;
    }
    xTaskNotifyGive(s_task);
}

// net_worker 가 받아 온 타일 처리 (loader 태스크)
static void handle_fetched(fetch_msg_t *m, const tile_request_t *req, uint8_t *chunk)
{
    int64_t expires = time(NULL) + m->max_age_s;
    if (m->status == 304) {
        write_meta(m->id, expires, m->etag);   // 바뀌지 않음: 기한만 늘린다
    } else if (m->status == 200 && m->png) {
        // 화면에 필요한 타일이면 캐시 칸에 바로 디코딩. 이미 캐시에 있거나(기한 갱신) 칸이 없으면 임시 버퍼에
        int slot = -1;
        uint8_t *dst = tile_cache_contains(m->id) ? NULL
                       : tile_cache_begin_load(m->id, req->ids, req->count, &slot);
        uint8_t *tmp = NULL;
        if (!dst) {
            dst = tmp = heap_caps_malloc(TILE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        esp_err_t err = dst ? png_tile_decode(m->png, m->len, dst, DARKEN) : ESP_ERR_NO_MEM;
        if (err == ESP_OK && write_tile(m->id, dst, chunk)) {
            write_meta(m->id, expires, m->etag);
        }
        if (slot >= 0) {
            tile_cache_end_load(slot, err == ESP_OK);
        }
        free(tmp);
        if (err == ESP_OK) {
            forget_missing(m->id);
            if (slot >= 0) {
                tile_ready_t ready = { .id = m->id, .found = true };
                app_event_post(APP_EVT_TILE_READY, &ready, sizeof(ready));
            }
        } else {
            ESP_LOGW(TAG, "tile %u/%u/%u: PNG %u bytes: %s", m->id.z, m->id.x, m->id.y,
                     (unsigned)m->len, esp_err_to_name(err));
        }
    }
    free(m->png);
    clear_inflight(m->id);
}

// ---- 요청 처리 ----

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
    // 스택을 아끼려고 PSRAM 에 둔다: 지금 요청, 새로 만드는 받을 목록
    tile_request_t *req = heap_caps_calloc(1, sizeof(*req), MALLOC_CAP_SPIRAM);
    tile_fetch_item_t *list = heap_caps_calloc(TILE_REQ_MAX, sizeof(*list), MALLOC_CAP_SPIRAM);
    configASSERT(req && list);
    unsigned loaded = 0;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        fetch_msg_t msg;
        while (s_done_q && xQueueReceive(s_done_q, &msg, 0) == pdTRUE) {
            handle_fetched(&msg, req, chunk);
        }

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

        int list_n = 0;
        bool complete = true;
        for (int i = 0; i < req->count; i++) {
            if (s_has_pending) {
                complete = false;
                xTaskNotifyGive(s_task);   // 더 새로운 요청 → 남은 타일은 버리고 다시 시작
                break;
            }
            tile_id_t id = req->ids[i];
            if (tile_cache_contains(id)) {
                continue;
            }
            if (is_missing(id)) {
                if (s_online) {
                    fetch_add(list, &list_n, id, NULL);
                }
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
            if (s_online) {
                char etag[TILE_ETAG_MAX];
                if (!ready.found) {
                    fetch_add(list, &list_n, id, NULL);
                } else if (needs_refresh(id, etag)) {
                    fetch_add(list, &list_n, id, etag);   // 기한이 지났어도 받을 때까지는 저장된 타일을 보여 준다
                }
            }
            if (!ready.found) {
                remember_missing(id);
                if (s_online) {
                    continue;   // 받아 오면 TILE_READY 를 보낸다 ("타일 없음" 알림을 띄우지 않음)
                }
            }
            app_event_post(APP_EVT_TILE_READY, &ready, sizeof(ready));
        }
        if (s_online && complete) {
            fetch_publish(list, list_n);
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
#if ONLINE
        if (!s_has_tiles) {
            make_dir(path);
            s_has_tiles = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
        }
        s_online = s_has_tiles;
        s_done_q = s_online ? xQueueCreate(DONE_QUEUE_LEN, sizeof(fetch_msg_t)) : NULL;
        s_online = s_done_q != NULL;
        if (s_online && !strstr(s_attr, CONFIG_APP_MAP_ONLINE_ATTRIBUTION)) {
            // SD 의 타일과 온라인 타일이 섞이므로 둘 다 표기한다. 자리가 모자라면 온라인 쪽 표기를 남긴다
            size_t need = strlen(s_attr) + 2 + strlen(CONFIG_APP_MAP_ONLINE_ATTRIBUTION) + 1;
            if (!s_attr[0] || need > sizeof(s_attr)) {
                strlcpy(s_attr, CONFIG_APP_MAP_ONLINE_ATTRIBUTION, sizeof(s_attr));
            } else {
                strlcat(s_attr, ", ", sizeof(s_attr));
                strlcat(s_attr, CONFIG_APP_MAP_ONLINE_ATTRIBUTION, sizeof(s_attr));
            }
        }
#endif
    }
#if ONLINE
    if (!s_online) {
        ESP_LOGW(TAG, "online tiles need an SD card (FAT32) - disabled");
    }
#endif
    ESP_LOGI(TAG, "map tiles %s%s, attribution \"%s\"", s_has_tiles ? "found" : "not found (grid only)",
             s_online ? " + online" : "", s_attr);

    BaseType_t ok = xTaskCreatePinnedToCore(loader_task, "tile_loader", TASK_STACK, NULL, TASK_PRIO, &s_task, TASK_CORE);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    return esp_event_handler_register(APP_EVENT, APP_EVT_REQ_TILES, on_app_event, NULL);
}
