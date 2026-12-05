// 네트워크 작업 태스크 (core 0)
// HTTPS 요청을 이 태스크 하나에서 순서대로 처리해 TLS 세션이 동시에 하나만 열리게 한다
// (TLS 세션 하나가 내부 RAM 을 수십 KB 사용).
//   - 펌웨어 업데이트 확인: CONFIG_APP_OTA_CHECK_INTERVAL_H 마다 (연결 직후, APP_EVT_REQ_OTA_CHECK 시 즉시)
//     설치(APP_EVT_REQ_OTA_START)는 다른 작업보다 먼저 실행한다 (끝나면 재부팅)
//   - Flightradar24: 공항 조회 → 항공기 폴링 → 사용량 조회 (2단계에서 추가)

#include "services.h"

#include <stdlib.h>
#include "app_storage.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "ota.h"
#include "sdkconfig.h"

#define NOTIFY_REFRESH      BIT0
#define NOTIFY_SETTINGS     BIT1
#define NOTIFY_OTA_CHECK    BIT2
#define NOTIFY_OTA_INSTALL  BIT3
#define OTA_RETRY_MS        (30 * 60 * 1000)
#define MAX_WAIT_MS         (60 * 60 * 1000)
#define TASK_STACK          (10 * 1024)   // TLS 핸드셰이크(ECDHE) + esp_https_ota 호출 깊이. 내부 RAM
#define STACK_WARN_BYTES    1536

static const char *TAG = "net_worker";

static TaskHandle_t s_task;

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
        xTaskNotify(s_task, NOTIFY_REFRESH | NOTIFY_OTA_CHECK, eSetBits);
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

static void worker(void *arg)
{
    app_settings_t *settings = calloc(1, sizeof(app_settings_t));
    configASSERT(settings);
    settings_load(settings);

    int64_t next_ota = 0;
    for (;;) {
        int64_t wait = next_ota - now_ms();
        if (wait < 0) {
            wait = 0;
        }
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(wait > MAX_WAIT_MS ? MAX_WAIT_MS : wait));

        if (bits & NOTIFY_SETTINGS) {
            settings_load(settings);
        }
        if (bits & NOTIFY_OTA_CHECK) {
            next_ota = 0;
        }
        if (bits & NOTIFY_OTA_INSTALL) {
            ota_install();   // 성공하면 곧 재부팅, 네트워크가 없으면 바로 실패를 알린다
            log_stack("OTA install");
        }
        if (!wifi_mgr_is_connected()) {
            // 연결되면 APP_EVT_WIFI_CONNECTED 로 깨어난다
            next_ota = now_ms() + MAX_WAIT_MS;
            continue;
        }

        if (now_ms() >= next_ota) {
            esp_err_t err = ota_check();   // 새 버전이면 APP_EVT_OTA_AVAILABLE
            next_ota = now_ms() + (err == ESP_OK || err == ESP_ERR_NOT_FOUND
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
        xTaskNotify(s_task, NOTIFY_REFRESH | NOTIFY_OTA_CHECK, eSetBits);
    }
    return ESP_OK;
}
