// 공유 상태 저장소와 APP_EVENT 발행 (app_state.h 참고).
#include "app_state.h"

#include <string.h>
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

ESP_EVENT_DEFINE_BASE(APP_EVENT);

static const char *TAG = "app_state";

static SemaphoreHandle_t s_lock;
static wifi_scan_t       s_scan;
static char              s_ip[16];
static airport_t         s_airport;
static api_status_t      s_api = { .credits_24h = -1 };

// 항공기 스냅샷 더블 버퍼 (PSRAM). s_front 는 UI 가 읽고, s_back 은 net_worker 가 채운다.
static SemaphoreHandle_t    s_ac_lock;
static aircraft_snapshot_t *s_front;
static aircraft_snapshot_t *s_back;

esp_err_t app_state_init(void)
{
    if (s_lock) {
        return ESP_OK;
    }
    s_lock = xSemaphoreCreateMutex();
    s_ac_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock && s_ac_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    s_front = heap_caps_calloc(1, sizeof(aircraft_snapshot_t), MALLOC_CAP_SPIRAM);
    s_back = heap_caps_calloc(1, sizeof(aircraft_snapshot_t), MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(s_front && s_back, ESP_ERR_NO_MEM, TAG, "aircraft snapshots");

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE) {   // 이미 만들어져 있으면 그대로 사용
        ESP_RETURN_ON_ERROR(err, TAG, "default event loop");
    }
    return ESP_OK;
}

esp_err_t app_event_post(app_event_id_t id, const void *data, size_t size)
{
    esp_err_t err = esp_event_post(APP_EVENT, id, data, size, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "post event %d failed: %s", id, esp_err_to_name(err));
    }
    return err;
}

#define STATE_SET(dst, src, evt)             \
    do {                                     \
        xSemaphoreTake(s_lock, portMAX_DELAY); \
        memcpy(&(dst), (src), sizeof(dst));  \
        xSemaphoreGive(s_lock);              \
        app_event_post((evt), NULL, 0);      \
    } while (0)

#define STATE_GET(out, src)                  \
    do {                                     \
        xSemaphoreTake(s_lock, portMAX_DELAY); \
        memcpy((out), &(src), sizeof(src));  \
        xSemaphoreGive(s_lock);              \
    } while (0)

void app_state_set_wifi_scan(const wifi_scan_t *s)  { STATE_SET(s_scan, s, APP_EVT_WIFI_SCAN_DONE); }
void app_state_get_wifi_scan(wifi_scan_t *out)      { STATE_GET(out, s_scan); }

void app_state_set_ip(const char *ip)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_ip, ip ? ip : "", sizeof(s_ip));
    xSemaphoreGive(s_lock);
}

void app_state_get_ip(char *out, size_t size)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(out, s_ip, size);
    xSemaphoreGive(s_lock);
}

void app_state_set_airport(const airport_t *a)      { STATE_SET(s_airport, a, APP_EVT_AIRPORT_UPDATED); }
void app_state_get_airport(airport_t *out)          { STATE_GET(out, s_airport); }

void app_state_set_api_status(const api_status_t *s) { STATE_SET(s_api, s, APP_EVT_API_STATUS); }
void app_state_get_api_status(api_status_t *out)     { STATE_GET(out, s_api); }

aircraft_snapshot_t *app_state_aircraft_back(void)
{
    return s_back;
}

void app_state_aircraft_publish(void)
{
    xSemaphoreTake(s_ac_lock, portMAX_DELAY);
    aircraft_snapshot_t *t = s_front;
    s_front = s_back;
    s_back = t;
    xSemaphoreGive(s_ac_lock);
    app_event_post(APP_EVT_AIRCRAFT_UPDATED, NULL, 0);
}

const aircraft_snapshot_t *app_state_aircraft_lock(void)
{
    xSemaphoreTake(s_ac_lock, portMAX_DELAY);
    return s_front;
}

void app_state_aircraft_unlock(void)
{
    xSemaphoreGive(s_ac_lock);
}
