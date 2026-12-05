// 네트워크 작업 태스크 (core 0)
// HTTPS 요청을 이 태스크 하나에서 순서대로 처리해 TLS 세션이 동시에 하나만 열리게 한다
// (TLS 세션 하나가 내부 RAM 을 수십 KB 사용).
//
//   1. 공항: 설정의 공항 코드가 바뀌거나 APP_EVT_REQ_SET_AIRPORT 를 받으면 조회한다.
//      airports/full 은 1회 50 크레딧이라 결과를 NVS 에 캐시하고, 같은 공항이면 다시 요청하지 않는다.
//   2. 항공기: poll_interval_s 마다 화면 영역(bounds)만 요청한다. 영역은 APP_EVT_REQ_VIEW_CHANGED 로 받은 값,
//      없으면 공항 중심 + 기본 줌의 화면 크기 + 10% 로 계산한다. 결과는 app_state 더블 버퍼로 넘긴다.
//   3. 사용량: 1시간마다 /api/usage?period=24h (상태 표시용. 예산 적용은 6단계)
//   4. 펌웨어 업데이트 확인: CONFIG_APP_OTA_CHECK_INTERVAL_H 마다. 설치(APP_EVT_REQ_OTA_START)는 가장 먼저 처리한다.
//
// 오류 처리 (CLAUDE.md 4.1)
//   400 / 404(항공기)  재시도 안 함 → 설정·영역이 바뀌면 재개
//   401               폴링 중지 → 설정(토큰)이 바뀌면 재개
//   402               폴링 중지 → 다음 날(현지 자정) 또는 설정 변경 시 재개
//   404(공항)          "공항을 찾을 수 없음" → 설정이 바뀔 때까지 대기
//   429               지수 백오프 10s → 20s → … 최대 5분
//   5xx / 통신 / JSON  백오프 후 재시도, 마지막 데이터는 stale 표시와 함께 유지

#include "services.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "app_storage.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fr24_client.h"
#include "fr24_parse.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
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

#define OTA_RETRY_MS        (30 * 60 * 1000)
#define USAGE_INTERVAL_MS   (60 * 60 * 1000)
#define BACKOFF_MIN_S       10
#define BACKOFF_MAX_S       300
#define NEVER               INT64_MAX
#define MAX_WAIT_MS         (60 * 60 * 1000)
#define TASK_STACK          (10 * 1024)   // TLS 핸드셰이크(ECDHE) + esp_https_ota 호출 깊이. 내부 RAM
#define STACK_WARN_BYTES    1536
#define AIRPORT_CACHE_KEY   "ap_cache"
#define HEAP_LOG_EVERY      60            // 폴링 n 회마다 남은 메모리 기록 (누수 확인)

// 지도 화면이 아직 영역을 알려 주지 않았을 때 쓰는 기본 화면 크기 (800x480 - 상태 표시줄)
#define DEFAULT_VIEW_W      800
#define DEFAULT_VIEW_H      432
#define VIEW_MARGIN         0.10

#ifdef CONFIG_APP_FR24_USE_SANDBOX
#define FR24_SANDBOX        true
#else
#define FR24_SANDBOX        false
#endif

static const char *TAG = "net_worker";

static TaskHandle_t  s_task;
static portMUX_TYPE  s_mux = portMUX_INITIALIZER_UNLOCKED;
static char          s_req_airport[5];   // APP_EVT_REQ_SET_AIRPORT (s_mux)
static geo_bounds_t  s_view;             // APP_EVT_REQ_VIEW_CHANGED (s_mux)

// 폴링 중지 사유 (재개 조건이 다름)
typedef enum {
    HALT_NONE,
    HALT_UNTIL_SETTINGS,        // 401, 토큰 없음, 공항 없음
    HALT_UNTIL_SETTINGS_OR_VIEW,// 400
    HALT_UNTIL_TOMORROW,        // 402
} halt_t;

typedef struct {
    app_settings_t settings;
    airport_t      airport;          // valid == false 면 아직 없음
    bool           airport_needed;   // 설정의 공항을 (캐시 또는 API 에서) 불러와야 함
    char           airport_pending[5];   // 조회할 코드 (REQ_SET_AIRPORT 면 성공 후 설정에 저장)
    bool           pending_from_request;
    geo_bounds_t   view;
    bool           has_view;
    api_status_t   st;
    halt_t         halt;
    int64_t        halt_until_ms;    // HALT_UNTIL_TOMORROW
    int            backoff_s;
    int64_t        next_poll, next_usage, next_ota, next_airport;
    unsigned       polls;
} worker_t;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static bool time_valid(void)
{
    return time(NULL) > 1700000000;   // 2023-11 이후면 SNTP 로 맞춘 시각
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
    w->st.sandbox = FR24_SANDBOX;
    app_state_set_api_status(&w->st);
}

static bool token_present(void)
{
    char *t = calloc(1, SETTINGS_FR24_TOKEN_MAX);
    bool ok = t && settings_get_fr24_token(t, SETTINGS_FR24_TOKEN_MAX) == ESP_OK && t[0];
    if (t) {
        memset(t, 0, SETTINGS_FR24_TOKEN_MAX);
        free(t);
    }
    return ok;
}

// 다음 현지 자정까지 (시간 동기화 전이면 1시간)
static int64_t ms_until_tomorrow(void)
{
    time_t now = time(NULL);
    if (!time_valid()) {
        return 3600 * 1000LL;
    }
    struct tm tm;
    localtime_r(&now, &tm);
    long left = 86400L - (tm.tm_hour * 3600L + tm.tm_min * 60L + tm.tm_sec);
    return (left + 60) * 1000LL;   // 자정 1분 뒤
}

static void next_backoff(worker_t *w)
{
    w->backoff_s = w->backoff_s ? w->backoff_s * 2 : BACKOFF_MIN_S;
    if (w->backoff_s > BACKOFF_MAX_S) {
        w->backoff_s = BACKOFF_MAX_S;
    }
}

// 요청 실패 공통 처리. 반환: 다시 시도할 때까지 기다릴 ms (중지면 NEVER)
static int64_t handle_failure(worker_t *w, esp_err_t err, int http, bool airport_request)
{
    w->st.last_http = http;
    w->st.stale = w->st.last_ok_at != 0 || w->st.state == FR24_STATE_OK;
    int64_t wait = NEVER;
    if (err == ESP_ERR_INVALID_STATE) {
        w->st.state = FR24_STATE_NO_TOKEN;
        w->halt = HALT_UNTIL_SETTINGS;
    } else if (http == 401) {
        w->st.state = FR24_STATE_BAD_TOKEN;
        w->halt = HALT_UNTIL_SETTINGS;
    } else if (http == 402) {
        w->st.state = FR24_STATE_NO_CREDITS;
        w->halt = HALT_UNTIL_TOMORROW;
        w->halt_until_ms = now_ms() + ms_until_tomorrow();
        wait = w->halt_until_ms - now_ms();
    } else if (http == 404 && airport_request) {
        w->st.state = FR24_STATE_AIRPORT_NOT_FOUND;
        w->halt = HALT_UNTIL_SETTINGS;
    } else if (http == 400 || http == 404 || err == ESP_ERR_INVALID_ARG) {
        w->st.state = FR24_STATE_BAD_REQUEST;
        w->halt = HALT_UNTIL_SETTINGS_OR_VIEW;
    } else if (http == 429) {
        w->st.state = FR24_STATE_RATE_LIMITED;
        next_backoff(w);
        wait = w->backoff_s * 1000LL;
    } else {
        w->st.state = http >= 500 ? FR24_STATE_SERVER_ERROR
                    : err == ESP_ERR_INVALID_RESPONSE ? FR24_STATE_PARSE_ERROR : FR24_STATE_NET_ERROR;
        next_backoff(w);
        int64_t poll_ms = w->settings.poll_interval_s * 1000LL;
        wait = w->backoff_s * 1000LL > poll_ms ? w->backoff_s * 1000LL : poll_ms;
    }
    w->st.retry_in_s = wait == NEVER ? 0 : (int)(wait / 1000);
    if (w->halt != HALT_NONE) {
        ESP_LOGW(TAG, "FR24 polling stopped (state %d, HTTP %d)", w->st.state, http);
    } else {
        ESP_LOGW(TAG, "FR24 request failed (state %d, HTTP %d), retry in %d s", w->st.state, http, w->st.retry_in_s);
    }
    publish_status(w);
    return wait;
}

static void clear_halt(worker_t *w)
{
    w->halt = HALT_NONE;
    w->backoff_s = 0;
    w->next_poll = 0;
}

// ---- 공항 ----

static bool airport_matches(const airport_t *a, const char *code)
{
    return a->valid && (strcmp(a->icao, code) == 0 || strcmp(a->iata, code) == 0);
}

static void use_airport(worker_t *w, const airport_t *a)
{
    w->airport = *a;
    w->has_view = false;   // 새 공항: 지도가 새 영역을 알려 줄 때까지 기본 영역
    app_state_set_airport(a);
    w->next_poll = 0;
}

// 공항을 캐시 또는 API 에서 불러온다. 반환: 다음 시도까지 ms (완료/중지면 NEVER)
static int64_t load_airport(worker_t *w)
{
    const char *code = w->airport_pending;
    airport_t *a = calloc(1, sizeof(airport_t));
    if (!a) {
        return 1000;
    }
    if (settings_get_blob(AIRPORT_CACHE_KEY, a, sizeof(*a)) == ESP_OK && airport_matches(a, code)) {
        ESP_LOGI(TAG, "airport %s from cache: %s", code, a->name);
        use_airport(w, a);
        w->airport_needed = false;
        free(a);
        return NEVER;
    }
    if (!wifi_mgr_is_connected()) {
        free(a);
        return NEVER;   // 연결되면 다시 시도
    }
    int http = 0;
    w->st.last_attempt_at = time(NULL);
    esp_err_t err = fr24_fetch_airport(code, a, &http);
    if (err != ESP_OK) {
        free(a);
        if (http == 404 || (err == ESP_FAIL && http == 400)) {
            app_event_post(APP_EVT_AIRPORT_ERROR, &http, sizeof(http));
        }
        int64_t wait = handle_failure(w, err, http, true);
        if (http == 404) {
            w->airport_needed = false;   // 설정이 바뀔 때까지 다시 묻지 않는다
        }
        return wait;
    }
    if (settings_set_blob(AIRPORT_CACHE_KEY, a, sizeof(*a)) != ESP_OK) {
        ESP_LOGW(TAG, "airport cache save failed");
    }
    if (w->pending_from_request && strcmp(w->settings.airport_code, code) != 0) {
        // 화면에서 고른 공항: 조회에 성공한 뒤에 설정에 저장한다
        strlcpy(w->settings.airport_code, code, sizeof(w->settings.airport_code));
        if (settings_save(&w->settings) == ESP_OK) {
            const app_settings_src_t src = APP_SETTINGS_SRC_DEVICE;
            app_event_post(APP_EVT_SETTINGS_CHANGED, &src, sizeof(src));
        }
    }
    w->st.state = FR24_STATE_OK;
    w->st.last_http = http;
    w->backoff_s = 0;
    publish_status(w);
    use_airport(w, a);
    w->airport_needed = false;
    free(a);
    log_stack("airport");
    return NEVER;
}

static void request_airport(worker_t *w, const char *code, bool from_request)
{
    strlcpy(w->airport_pending, code, sizeof(w->airport_pending));
    w->pending_from_request = from_request;
    w->airport_needed = true;
    w->next_airport = 0;
}

// ---- 항공기 ----

static void poll_aircraft(worker_t *w)
{
    geo_bounds_t b = w->has_view ? w->view
                   : fr24_bounds_around(w->airport.lat, w->airport.lon, w->settings.default_zoom,
                                        DEFAULT_VIEW_W, DEFAULT_VIEW_H, VIEW_MARGIN);
    aircraft_snapshot_t *snap = app_state_aircraft_back();
    int http = 0;
    w->st.last_attempt_at = time(NULL);
    esp_err_t err = fr24_fetch_positions(&b, w->settings.max_aircraft, snap, &http);
    if (err != ESP_OK) {
        int64_t wait = handle_failure(w, err, http, false);
        w->next_poll = wait == NEVER ? NEVER : now_ms() + wait;
        return;
    }
    app_state_aircraft_publish();
    w->st.state = FR24_STATE_OK;
    w->st.last_http = http;
    w->st.last_ok_at = snap->fetched_at;
    w->st.stale = false;
    w->st.retry_in_s = 0;
    w->st.last_poll_credits = snap->count ? snap->count * FR24_CREDITS_PER_AIRCRAFT_FULL : FR24_CREDITS_EMPTY_RESPONSE;
    w->backoff_s = 0;
    publish_status(w);
    w->next_poll = now_ms() + w->settings.poll_interval_s * 1000LL;

    w->polls++;
    char bstr[64] = "";
    fr24_format_bounds(&b, bstr, sizeof(bstr));
    ESP_LOGI(TAG, "poll #%u: %d aircraft, ~%ld credits, bounds %s", w->polls, snap->count,
             (long)w->st.last_poll_credits, bstr);
    if (w->polls == 1) {
        log_stack("first poll");
    }
    if (w->polls == 1 || w->polls % HEAP_LOG_EVERY == 0) {
        log_heap("poll");
    }
    if (w->next_usage == NEVER) {
        w->next_usage = 0;   // 첫 성공 뒤 사용량 확인
    }
}

static void check_usage(worker_t *w)
{
    long credits = 0;
    int http = 0;
    esp_err_t err = fr24_fetch_usage_24h(&credits, &http);
    w->next_usage = now_ms() + USAGE_INTERVAL_MS;
    if (err == ESP_OK) {
        w->st.credits_24h = credits > INT32_MAX ? INT32_MAX : (int32_t)credits;
        publish_status(w);
    } else if (http == 401 || http == 402) {
        handle_failure(w, err, http, false);   // 폴링도 같은 이유로 멈춘다
    }
}

// ---- 태스크 ----

static void apply_settings(worker_t *w, bool first)
{
    char old_code[sizeof(w->settings.airport_code)];
    strlcpy(old_code, w->settings.airport_code, sizeof(old_code));
    settings_load(&w->settings);
    if (first || strcmp(old_code, w->settings.airport_code) != 0 || !w->airport.valid) {
        request_airport(w, w->settings.airport_code, false);
    }
    // 토큰·공항·주기가 바뀌었을 수 있으므로 멈춘 상태를 풀고 바로 다시 시도한다
    clear_halt(w);
    w->st.retry_in_s = 0;
    if (!token_present()) {
        w->st.state = FR24_STATE_NO_TOKEN;
        w->halt = HALT_UNTIL_SETTINGS;
        ESP_LOGW(TAG, "no FR24 API token: set it in the settings page");
    } else if (w->st.state == FR24_STATE_NO_TOKEN || w->st.state == FR24_STATE_BAD_TOKEN ||
               w->st.state == FR24_STATE_NO_CREDITS || w->st.state == FR24_STATE_AIRPORT_NOT_FOUND ||
               w->st.state == FR24_STATE_BAD_REQUEST) {
        w->st.state = FR24_STATE_IDLE;
    }
    publish_status(w);
}

static int64_t min64(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

static void worker(void *arg)
{
    worker_t *w = calloc(1, sizeof(worker_t));
    configASSERT(w);
    w->st.credits_24h = -1;
    w->next_ota = NEVER;
    w->next_usage = NEVER;
    w->next_poll = 0;
    apply_settings(w, true);
    load_airport(w);   // 캐시가 있으면 Wi-Fi 없이도 공항을 바로 표시

    for (;;) {
        int64_t next = w->next_ota;
        if (w->airport_needed) {
            next = min64(next, w->next_airport);
        }
        if (w->halt == HALT_NONE && w->airport.valid) {
            next = min64(min64(next, w->next_poll), w->next_usage);
        }
        if (w->halt == HALT_UNTIL_TOMORROW) {
            next = min64(next, w->halt_until_ms);
        }
        // 연결이 끊겨 있으면 APP_EVT_WIFI_CONNECTED(또는 OTA 설치 요청)가 깨울 때까지 기다린다
        int64_t wait = next == NEVER || !wifi_mgr_is_connected() ? MAX_WAIT_MS : next - now_ms();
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
                request_airport(w, norm, true);
                if (w->halt == HALT_UNTIL_SETTINGS && w->st.state == FR24_STATE_AIRPORT_NOT_FOUND) {
                    clear_halt(w);
                }
            }
        }
        if (bits & NOTIFY_VIEW) {
            taskENTER_CRITICAL(&s_mux);
            w->view = s_view;
            taskEXIT_CRITICAL(&s_mux);
            w->has_view = true;
            if (w->halt == HALT_UNTIL_SETTINGS_OR_VIEW) {
                clear_halt(w);
            }   // 그 밖에는 다음 폴링에 새 영역을 쓴다
        }
        if (bits & NOTIFY_REFRESH && w->halt == HALT_NONE) {
            w->next_poll = 0;
        }
        if (bits & NOTIFY_OTA_CHECK) {
            w->next_ota = 0;
        }
        if (bits & NOTIFY_WIFI) {
            w->next_airport = 0;
            if (w->halt == HALT_NONE) {
                w->next_poll = 0;
            }
        }
        if (w->halt == HALT_UNTIL_TOMORROW && now_ms() >= w->halt_until_ms) {
            ESP_LOGI(TAG, "new day: resuming FR24 polling");
            clear_halt(w);
            w->st.state = FR24_STATE_IDLE;
            publish_status(w);
        }

        if (!wifi_mgr_is_connected()) {
            if (w->st.state == FR24_STATE_OK && !w->st.stale) {
                w->st.stale = true;   // 연결되면 APP_EVT_WIFI_CONNECTED 로 깨어난다
                publish_status(w);
            }
            continue;
        }

        // 1) 공항
        if (w->airport_needed && now_ms() >= w->next_airport) {
            int64_t retry = load_airport(w);
            w->next_airport = retry == NEVER ? NEVER : now_ms() + retry;
        }
        // 2) 항공기
        if (w->halt == HALT_NONE && w->airport.valid && !w->airport_needed && now_ms() >= w->next_poll) {
            poll_aircraft(w);
        }
        // 3) 사용량
        if (w->halt == HALT_NONE && now_ms() >= w->next_usage) {
            check_usage(w);
        }
        // 4) 펌웨어 업데이트 확인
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
