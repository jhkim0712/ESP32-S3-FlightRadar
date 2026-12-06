// 네트워크 작업 태스크 (core 0)
// HTTPS 요청을 이 태스크 하나에서 순서대로 처리해 TLS 세션이 동시에 하나만 열리게 한다
// (TLS 세션 하나가 내부 RAM 을 수십 KB 사용).
//
//   1. 공항: 설정의 공항 코드가 바뀌거나 APP_EVT_REQ_SET_AIRPORT 를 받으면 LittleFS 의 공항 표에서 찾는다
//      (네트워크 불필요). 화면에서 고른 공항은 찾은 뒤에 설정에 저장한다.
//   2. 항공기: poll_interval_s 마다 공개 ADS-B API(adsb.fi / adsb.lol)에 화면 영역을 덮는 원(중심 + 반경)을
//      요청하고, 화면 영역 밖은 버린 뒤 가까운 순으로 max_aircraft 대를 app_state 더블 버퍼로 넘긴다.
//      영역은 APP_EVT_REQ_VIEW_CHANGED 로 받은 값, 없으면 공항 중심 + 기본 줌의 화면 크기 + 10%.
//   3. 펌웨어 업데이트 확인: CONFIG_APP_OTA_CHECK_INTERVAL_H 마다. 설치(APP_EVT_REQ_OTA_START)는 가장 먼저 처리한다.
//
// 폴링을 멈추는 경우: Wi-Fi 끊김, 400/404, UI 가 APP_EVT_REQ_PAUSE 로 알린 이유(설정 화면, 화면 꺼짐 예약).
// 멈춤이 풀리면 바로 다시 요청하되, 마지막 요청에서 SETTINGS_POLL_MIN_S(5초)는 띄운다.
//
// 오류 처리
//   400 / 404              재시도 안 함 → 설정·영역이 바뀌면 재개
//   429                    지수 백오프 10s → 20s → … 최대 5분
//   401 / 403              같은 백오프 (제공자가 키를 요구하게 되었거나 차단). 상태 표시줄에 "접근 거부"
//   5xx / 통신 / JSON       백오프(폴링 주기보다 짧지 않게), 마지막 데이터는 stale 표시와 함께 유지

#include "services.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "adsb_client.h"
#include "adsb_parse.h"
#include "airport_db.h"
#include "app_storage.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "geo.h"
#include "net.h"
#include "ota.h"
#include "sdkconfig.h"

#define NOTIFY_REFRESH      BIT0
#define NOTIFY_SETTINGS     BIT1
#define NOTIFY_OTA_CHECK    BIT2
#define NOTIFY_OTA_INSTALL  BIT3
#define NOTIFY_AIRPORT      BIT4    // s_req_airport 에 새 공항 코드
#define NOTIFY_VIEW         BIT5    // s_view 에 새 영역
#define NOTIFY_WIFI         BIT6
#define NOTIFY_PAUSE        BIT7    // s_pause 가 바뀜

#define AIRPORT_DB_PATH     STORAGE_LFS_MOUNT_POINT "/airports.tsv"
#define OTA_RETRY_MS        (30 * 60 * 1000)
#define BACKOFF_MIN_S       10
#define BACKOFF_MAX_S       300
#define NEVER               INT64_MAX
#define MAX_WAIT_MS         (60 * 60 * 1000)
#define TASK_STACK          (10 * 1024)   // TLS 핸드셰이크(ECDHE) + esp_https_ota 호출 깊이. 내부 RAM
#define STACK_WARN_BYTES    1536
#define HEAP_LOG_EVERY      60            // 폴링 n 회마다 남은 메모리 기록 (누수 확인)

// 지도 화면이 아직 영역을 알려 주지 않았을 때 쓰는 기본 화면 크기 (800x480 - 상태 표시줄)
#define DEFAULT_VIEW_W      800
#define DEFAULT_VIEW_H      432
#define VIEW_MARGIN         0.10

static const char *TAG = "net_worker";

static TaskHandle_t  s_task;
static portMUX_TYPE  s_mux = portMUX_INITIALIZER_UNLOCKED;
static char          s_req_airport[5];   // APP_EVT_REQ_SET_AIRPORT (s_mux)
static geo_bounds_t  s_view;             // APP_EVT_REQ_VIEW_CHANGED (s_mux)
static uint32_t      s_pause;            // APP_EVT_REQ_PAUSE (s_mux)

typedef struct {
    app_settings_t settings;
    airport_t      airport;          // valid == false 면 아직 없음
    geo_bounds_t   view;
    bool           has_view;
    api_status_t   st;
    bool           halted;           // 400/404: 설정·영역이 바뀔 때까지 폴링 안 함
    int            backoff_s;
    uint32_t       paused;           // app_pause_t 비트
    int64_t        last_poll;        // 마지막 항공기 요청 시각 (ms, 0 = 없음)
    int64_t        next_poll, next_ota;
    unsigned       polls;
} worker_t;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void on_app_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (!s_task) {
        return;
    }
    switch (id) {
    case APP_EVT_WIFI_CONNECTED:
        xTaskNotify(s_task, NOTIFY_WIFI | NOTIFY_OTA_CHECK, eSetBits);
        break;
    case APP_EVT_REQ_REFRESH:
        xTaskNotify(s_task, NOTIFY_REFRESH, eSetBits);
        break;
    case APP_EVT_SETTINGS_CHANGED:
        xTaskNotify(s_task, NOTIFY_SETTINGS, eSetBits);
        break;
    case APP_EVT_REQ_OTA_CHECK:
        xTaskNotify(s_task, NOTIFY_OTA_CHECK, eSetBits);
        break;
    case APP_EVT_REQ_OTA_START:
        xTaskNotify(s_task, NOTIFY_OTA_INSTALL, eSetBits);
        break;
    case APP_EVT_REQ_SET_AIRPORT:
        if (data) {
            taskENTER_CRITICAL(&s_mux);
            memcpy(s_req_airport, data, sizeof(s_req_airport));
            s_req_airport[sizeof(s_req_airport) - 1] = '\0';
            taskEXIT_CRITICAL(&s_mux);
            xTaskNotify(s_task, NOTIFY_AIRPORT, eSetBits);
        }
        break;
    case APP_EVT_REQ_PAUSE:
        if (data) {
            taskENTER_CRITICAL(&s_mux);
            s_pause = *(const uint32_t *)data;
            taskEXIT_CRITICAL(&s_mux);
            xTaskNotify(s_task, NOTIFY_PAUSE, eSetBits);
        }
        break;
    case APP_EVT_REQ_VIEW_CHANGED:
        if (data) {
            taskENTER_CRITICAL(&s_mux);
            memcpy(&s_view, data, sizeof(s_view));
            taskEXIT_CRITICAL(&s_mux);
            xTaskNotify(s_task, NOTIFY_VIEW, eSetBits);
        }
        break;
    default:
        break;
    }
}

// 무거운 작업 뒤 남은 스택을 기록한다 (넘치면 옆 메모리를 덮어써 엉뚱한 곳에서 멈추므로 미리 확인)
static void log_stack(const char *after)
{
    unsigned left = (unsigned)uxTaskGetStackHighWaterMark(NULL);
    if (left < STACK_WARN_BYTES) {
        ESP_LOGW(TAG, "stack nearly full after %s: %u bytes left", after, left);
    } else {
        ESP_LOGI(TAG, "stack after %s: %u bytes left", after, left);
    }
}

static void log_heap(const char *after)
{
    ESP_LOGI(TAG, "free heap after %s: internal %u KB (largest %u KB), PSRAM %u KB", after,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

static void publish_status(worker_t *w)
{
    w->st.source = w->settings.data_source;
    w->st.paused = w->paused;
    app_state_set_api_status(&w->st);
}

static void next_backoff(worker_t *w)
{
    w->backoff_s = w->backoff_s ? w->backoff_s * 2 : BACKOFF_MIN_S;
    if (w->backoff_s > BACKOFF_MAX_S) {
        w->backoff_s = BACKOFF_MAX_S;
    }
}

static void resume(worker_t *w)
{
    w->halted = false;
    w->backoff_s = 0;
    w->next_poll = 0;
}

// ---- 공항 ----

// code 를 공항 표에서 찾는다. from_request: 화면에서 고른 공항 (찾으면 설정에 저장, 못 찾으면 이전 공항 유지)
static void load_airport(worker_t *w, const char *code, bool from_request)
{
    airport_t *a = calloc(1, sizeof(airport_t));
    if (!a) {
        return;
    }
    int64_t t0 = now_ms();
    airport_db_result_t res = airport_db_find(AIRPORT_DB_PATH, code, a);
    if (res != AIRPORT_DB_OK) {
        ESP_LOGW(TAG, "airport %s: %s", code,
                 res == AIRPORT_DB_NO_FILE ? "no airport table " AIRPORT_DB_PATH : "not found");
        int reason = (int)res;
        app_event_post(APP_EVT_AIRPORT_ERROR, &reason, sizeof(reason));
        if (!from_request || !w->airport.valid) {
            w->st.state = res == AIRPORT_DB_NO_FILE ? API_STATE_NO_AIRPORT_DB : API_STATE_AIRPORT_NOT_FOUND;
            publish_status(w);
        }
        free(a);
        return;
    }
    ESP_LOGI(TAG, "airport %s: %s / %s (%.4f, %.4f), %d runway ends, %d ms", code, a->icao, a->name, a->lat, a->lon,
             a->runway_count, (int)(now_ms() - t0));
    if (from_request && strcmp(w->settings.airport_code, code) != 0) {
        strlcpy(w->settings.airport_code, code, sizeof(w->settings.airport_code));
        if (settings_save(&w->settings) == ESP_OK) {
            const app_settings_src_t src = APP_SETTINGS_SRC_DEVICE;
            app_event_post(APP_EVT_SETTINGS_CHANGED, &src, sizeof(src));
        }
    }
    if (settings_add_recent_airport(a->icao[0] ? a->icao : a->iata) != ESP_OK) {   // 공항 입력 화면의 최근 공항
        ESP_LOGW(TAG, "recent airports not saved");
    }
    w->airport = *a;
    w->has_view = false;   // 새 공항: 지도가 새 영역을 알려 줄 때까지 기본 영역
    app_state_set_airport(a);
    free(a);
    if (w->st.state == API_STATE_AIRPORT_NOT_FOUND || w->st.state == API_STATE_NO_AIRPORT_DB) {
        w->st.state = API_STATE_IDLE;
        publish_status(w);
    }
    resume(w);
}

// ---- 항공기 ----

static void poll_aircraft(worker_t *w)
{
    geo_bounds_t b = w->has_view ? w->view
                   : geo_view_bounds(w->airport.lat, w->airport.lon, w->settings.default_zoom,
                                     DEFAULT_VIEW_W, DEFAULT_VIEW_H, VIEW_MARGIN);
    double clat = (b.north + b.south) / 2, clon = (b.west + b.east) / 2;
    int radius = adsb_radius_nm(clat, clon, &b);
    if (radius > CONFIG_APP_MAX_RADIUS_NM) {
        radius = CONFIG_APP_MAX_RADIUS_NM;
    }
    if (radius < 1) {
        radius = 1;
    }

    aircraft_snapshot_t *snap = app_state_aircraft_back();
    int http = 0, in_range = 0;
    w->last_poll = now_ms();
    w->st.last_attempt_at = time(NULL);
    w->st.radius_nm = radius;
    esp_err_t err = adsb_fetch(w->settings.data_source, clat, clon, radius, &b, w->settings.max_aircraft, snap,
                               &in_range, &http);
    w->st.last_http = http;
    int64_t poll_ms = w->settings.poll_interval_s * 1000LL;
    if (err != ESP_OK) {
        w->st.stale = w->st.last_ok_at != 0;
        if (http == 400 || http == 404 || err == ESP_ERR_INVALID_ARG) {
            w->st.state = API_STATE_BAD_REQUEST;
            w->halted = true;
            w->next_poll = NEVER;
            w->st.retry_in_s = 0;
            ESP_LOGW(TAG, "request rejected (HTTP %d): waiting for a settings or view change", http);
        } else {
            w->st.state = http == 429                ? API_STATE_RATE_LIMITED
                        : http == 401 || http == 403 ? API_STATE_DENIED
                        : http >= 500                ? API_STATE_SERVER_ERROR
                        : err == ESP_ERR_INVALID_RESPONSE ? API_STATE_PARSE_ERROR
                                                     : API_STATE_NET_ERROR;
            next_backoff(w);
            int64_t wait = w->backoff_s * 1000LL;
            if (http != 429 && wait < poll_ms) {
                wait = poll_ms;
            }
            w->next_poll = now_ms() + wait;
            w->st.retry_in_s = (int)(wait / 1000);
            ESP_LOGW(TAG, "%s failed (state %d, HTTP %d), retry in %d s", adsb_source_name(w->settings.data_source),
                     w->st.state, http, w->st.retry_in_s);
        }
        publish_status(w);
        return;
    }
    app_state_aircraft_publish();
    w->st.state = API_STATE_OK;
    w->st.last_ok_at = snap->fetched_at;
    w->st.stale = false;
    w->st.retry_in_s = 0;
    w->st.in_range = in_range;
    w->st.shown = snap->count;
    w->backoff_s = 0;
    publish_status(w);
    w->next_poll = now_ms() + poll_ms;

    w->polls++;
    ESP_LOGI(TAG, "poll #%u %s: %d shown / %d in view, radius %d NM", w->polls,
             adsb_source_name(w->settings.data_source), snap->count, in_range, radius);
    if (w->polls == 1) {
        log_stack("first poll");
    }
    if (w->polls == 1 || w->polls % HEAP_LOG_EVERY == 0) {
        log_heap("poll");
    }
}

// ---- 태스크 ----

static void apply_settings(worker_t *w, bool first)
{
    char old_code[sizeof(w->settings.airport_code)];
    strlcpy(old_code, w->settings.airport_code, sizeof(old_code));
    settings_load(&w->settings);
    if (first || strcmp(old_code, w->settings.airport_code) != 0 || !w->airport.valid) {
        load_airport(w, w->settings.airport_code, false);
    }
    // 소스·주기·최대 수가 바뀌었을 수 있으므로 멈춘 상태를 풀고 바로 다시 요청한다
    resume(w);
    w->st.retry_in_s = 0;
    publish_status(w);
}

static int64_t min64(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

// 폴링할 수 있는 상태인지 (Wi-Fi 는 따로 본다)
static bool can_poll(const worker_t *w)
{
    return !w->halted && !w->paused && w->airport.valid;
}

static void apply_pause(worker_t *w, uint32_t paused)
{
    if (paused == w->paused) {
        return;
    }
    bool resumed = w->paused && !paused;
    w->paused = paused;
    ESP_LOGI(TAG, "polling %s (0x%x)", paused ? "paused" : "resumed", (unsigned)paused);
    if (resumed && w->backoff_s == 0) {
        // 멈춘 사이 데이터가 오래됐으므로 바로 갱신. 설정 화면을 열었다 닫기를 반복해도 5초 간격은 지킨다
        int64_t earliest = w->last_poll ? w->last_poll + SETTINGS_POLL_MIN_S * 1000LL : 0;
        w->next_poll = earliest > now_ms() ? earliest : 0;
    }
    publish_status(w);
}

static void worker(void *arg)
{
    worker_t *w = calloc(1, sizeof(worker_t));
    configASSERT(w);
    w->next_ota = NEVER;
    apply_settings(w, true);   // 공항 표는 LittleFS 에 있으므로 Wi-Fi 없이도 공항을 바로 표시
    log_stack("airport");

    for (;;) {
        bool online = wifi_mgr_is_connected();
        int64_t next = w->next_ota;
        if (can_poll(w)) {
            next = min64(next, w->next_poll);
        }
        // 연결이 끊겨 있으면 APP_EVT_WIFI_CONNECTED(또는 OTA 설치 요청)가 깨울 때까지 기다린다
        int64_t wait = next == NEVER || !online ? MAX_WAIT_MS : next - now_ms();
        if (wait < 0) {
            wait = 0;
        }
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(wait > MAX_WAIT_MS ? MAX_WAIT_MS : wait));

        if (bits & NOTIFY_OTA_INSTALL) {
            ota_install();   // 성공하면 곧 재부팅, 네트워크가 없으면 바로 실패를 알린다
            log_stack("OTA install");
        }
        if (bits & NOTIFY_SETTINGS) {
            apply_settings(w, false);
        }
        if (bits & NOTIFY_AIRPORT) {
            char code[5], norm[5];
            taskENTER_CRITICAL(&s_mux);
            memcpy(code, s_req_airport, sizeof(code));
            taskEXIT_CRITICAL(&s_mux);
            if (settings_normalize_airport(code, norm)) {
                load_airport(w, norm, true);
            }
        }
        if (bits & NOTIFY_PAUSE) {
            taskENTER_CRITICAL(&s_mux);
            uint32_t paused = s_pause;
            taskEXIT_CRITICAL(&s_mux);
            apply_pause(w, paused);
        }
        if (bits & NOTIFY_VIEW) {
            taskENTER_CRITICAL(&s_mux);
            w->view = s_view;
            taskEXIT_CRITICAL(&s_mux);
            w->has_view = true;
            if (w->halted) {
                resume(w);
            }   // 그 밖에는 다음 폴링에 새 영역을 쓴다
        }
        if (bits & NOTIFY_REFRESH && !w->halted) {
            w->next_poll = 0;
        }
        if (bits & NOTIFY_OTA_CHECK) {
            w->next_ota = 0;
        }
        if (bits & NOTIFY_WIFI && !w->halted) {
            w->next_poll = 0;
        }

        if (!wifi_mgr_is_connected()) {
            if (w->st.state == API_STATE_OK && !w->st.stale) {
                w->st.stale = true;
                publish_status(w);
            }
            continue;
        }
        if (can_poll(w) && now_ms() >= w->next_poll) {
            poll_aircraft(w);
        }
        if (now_ms() >= w->next_ota) {
            esp_err_t err = ota_check();   // 새 버전이면 APP_EVT_OTA_AVAILABLE
            w->next_ota = now_ms() + (err == ESP_OK || err == ESP_ERR_NOT_FOUND
                                      ? (int64_t)CONFIG_APP_OTA_CHECK_INTERVAL_H * 3600 * 1000 : OTA_RETRY_MS);
            log_stack("OTA check");
        }
    }
}

// cJSON 노드(작은 할당 다수)가 내부 RAM 을 차지하지 않도록 PSRAM 에 할당
static void *json_malloc(size_t size)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(size);
}

esp_err_t net_worker_start(void)
{
    cJSON_Hooks hooks = { .malloc_fn = json_malloc, .free_fn = free };
    cJSON_InitHooks(&hooks);

    ESP_RETURN_ON_ERROR(esp_event_handler_register(APP_EVENT, ESP_EVENT_ANY_ID, on_app_event, NULL),
                        TAG, "event handler");
    BaseType_t ok = xTaskCreatePinnedToCore(worker, "net_worker", TASK_STACK, NULL, 5, &s_task, 0);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    if (wifi_mgr_is_connected()) {
        xTaskNotify(s_task, NOTIFY_WIFI | NOTIFY_OTA_CHECK, eSetBits);
    }
    return ESP_OK;
}
