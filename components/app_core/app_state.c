// 공유 상태 저장소와 APP_EVENT 발행 (app_state.h 참고).
#include "app_state.h"

#include <string.h>
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

ESP_EVENT_DEFINE_BASE(APP_EVENT);

static const char *TAG = "app_state";

static SemaphoreHandle_t s_lock;
static wifi_scan_t       s_scan;
static char              s_ip[16];

esp_err_t app_state_init(void)
{
    if (s_lock) {
        return ESP_OK;
    }
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");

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
