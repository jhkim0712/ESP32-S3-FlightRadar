// Flight Radar 진입점.
// 초기화 순서만 담당하고, 각 기능은 components/ 의 모듈이 소유한다.

#include <stdlib.h>
#include <time.h>

#include "app_state.h"
#include "app_storage.h"
#include "board.h"
#include "net.h"
#include "ota.h"
#include "services.h"
#include "tile_loader.h"
#include "ui.h"
#include "web_server.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "main";

static void init_nvs()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void log_heap(const char *when)
{
    ESP_LOGI(TAG, "free heap (%s): internal %u KB (largest %u KB), PSRAM %u KB", when,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "Flight Radar v%s", esp_app_get_description()->version);

    init_nvs();
    setenv("TZ", CONFIG_APP_TZ, 1);   // KST-9: localtime() 이 한국 시간을 반환
    tzset();
    ESP_ERROR_CHECK(app_state_init());

    if (storage_init() != ESP_OK) {
        ESP_LOGW(TAG, "LittleFS unavailable (Korean font disabled)");
    }
    app_settings_t settings;
    ESP_ERROR_CHECK(settings_load(&settings));
    ESP_LOGI(TAG, "airport %s, poll %d s, limit %d", settings.airport_code, settings.poll_interval_s,
             settings.max_aircraft);

    static board_handles_t hw;
    board_config_t board_cfg = BOARD_CONFIG_DEFAULT();
    board_cfg.lcd_num_fbs = ui_board_num_fbs(settings.rotation);
    ESP_ERROR_CHECK(board_init(&board_cfg, &hw));

    // 지도 타일(/sdcard/tiles)용. SD 카드가 없어도 부팅은 계속한다 (타일 대신 격자 표시).
    // 지도 화면이 처음부터 저작권 문구(tiles/attribution.txt)를 쓰도록 UI 보다 먼저 시작한다.
    bool sd = board_sdcard_mount() == ESP_OK;
    if (!sd) {
        ESP_LOGW(TAG, "SD card unavailable (map tiles disabled)");
    }
    ESP_ERROR_CHECK(tile_loader_start(sd ? BOARD_SD_MOUNT_POINT : NULL));
    ESP_ERROR_CHECK(ui_init(&hw, &settings));

    // Wi-Fi 는 SSID 가 비어 있어도 시작한다 (설정 페이지 스캔에 필요)
    ESP_ERROR_CHECK(wifi_mgr_start(settings.wifi_ssid, settings.wifi_pass));
    ESP_ERROR_CHECK(time_sync_start());
    ESP_ERROR_CHECK(ota_init());           // 업데이트 직후면 60초 뒤 롤백 취소
    ESP_ERROR_CHECK(net_worker_start());   // 공항·항공기 조회 / 업데이트 확인
    if (web_server_start() != ESP_OK) {    // 브라우저 설정 페이지 (없어도 기기는 동작)
        ESP_LOGW(TAG, "web server unavailable");
    }

    log_heap("boot");
}
