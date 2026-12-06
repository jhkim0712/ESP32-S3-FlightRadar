// LVGL 포팅과 UI 루트.
//
// 렌더링 방식 (800x480 RGB565, PSRAM 프레임버퍼 2개)
//   - direct_mode + avoid_tearing: LVGL 이 RGB 드라이버의 프레임버퍼에 직접 그리고
//     VSYNC 에 맞춰 두 버퍼를 교대로 표시한다. 별도 draw buffer 가 없어 PSRAM 복사가 줄어든다.
//   - bb_mode: RGB 드라이버의 bounce buffer 사용 (board_lcd.c)
//
// 데이터 흐름
//   서비스 → app_state_set_*() → APP_EVENT → on_app_event() → lv_async_call → lv_subject 갱신
//   → 각 위젯의 observer 가 자기 자신을 다시 그림. 위젯이 삭제되면 observer 도 자동 해제된다.

#include "ui.h"
#include "ui_internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "app_state.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ui";

lv_subject_t ui_subj_time;
lv_subject_t ui_subj_wifi;
lv_subject_t ui_subj_wifi_scan;
lv_subject_t ui_subj_airport;
lv_subject_t ui_subj_aircraft;
lv_subject_t ui_subj_api;

static lv_display_t *s_disp;
static ui_rotation_t s_rotation;
static char          s_airport[5];

ui_rotation_t ui_active_rotation(void)
{
    return s_rotation;
}

const char *ui_airport_code(void)
{
    return s_airport;
}

static void subjects_init(void)
{
    lv_subject_init_int(&ui_subj_time, (int32_t)time(NULL));
    lv_subject_init_int(&ui_subj_wifi, 0);
    lv_subject_init_int(&ui_subj_wifi_scan, 0);
    lv_subject_init_int(&ui_subj_airport, 0);
    lv_subject_init_int(&ui_subj_aircraft, 0);
    lv_subject_init_int(&ui_subj_api, 0);
}

static void bump(lv_subject_t *s)
{
    lv_subject_set_int(s, lv_subject_get_int(s) + 1);
}

void ui_pause_update(void)
{
    static uint32_t sent;   // net_worker 도 0(폴링 중)에서 시작한다
    uint32_t paused = (ui_settings_is_open() ? APP_PAUSE_SETTINGS : 0) | (ui_screen_is_off() ? APP_PAUSE_SCREEN_OFF : 0);
    if (paused != sent) {
        sent = paused;
        app_event_post(APP_EVT_REQ_PAUSE, &paused, sizeof(paused));
    }
}

void ui_settings_applied(const app_settings_t *s)
{
    ui_aircraft_set_trails(s->show_trails);
    ui_screen_power_apply(s);
    if (strcmp(s_airport, s->airport_code) != 0) {
        strlcpy(s_airport, s->airport_code, sizeof(s_airport));
        bump(&ui_subj_airport);
    }
}

void ui_airport_title(char *out, size_t size)
{
    airport_t *a = lv_malloc(sizeof(airport_t));
    if (a) {
        app_state_get_airport(a);
    }
    if (a && a->valid && (strcmp(a->icao, s_airport) == 0 || strcmp(a->iata, s_airport) == 0)) {
        snprintf(out, size, "%s %s", a->icao[0] ? a->icao : a->iata, a->name);
    } else {
        strlcpy(out, s_airport, size);
    }
    lv_free(a);
}

void ui_api_status_text(char *out, size_t size, bool *is_error)
{
    api_status_t st;
    app_state_get_api_status(&st);
    *is_error = true;
    if (st.paused & APP_PAUSE_SETTINGS) {
        *is_error = false;
        strlcpy(out, TR("Paused", "갱신 멈춤"), size);   // 설정 화면에서는 폴링하지 않는다
        return;
    }
    switch (st.state) {
    case API_STATE_AIRPORT_NOT_FOUND: strlcpy(out, TR("Airport not found", "공항을 찾을 수 없음"), size); return;
    case API_STATE_NO_AIRPORT_DB:     strlcpy(out, TR("No airport table", "공항 표 파일 없음"), size); return;
    case API_STATE_BAD_REQUEST:       snprintf(out, size, TR("Data error %d", "데이터 요청 오류 %d"), st.last_http); return;
    case API_STATE_RATE_LIMITED:      snprintf(out, size, TR("Rate limited, %ds", "요청 한도 초과, %d초"), st.retry_in_s); return;
    case API_STATE_DENIED:            snprintf(out, size, TR("Access denied, %ds", "접근 거부, %d초"), st.retry_in_s); return;
    default: break;
    }
    *is_error = st.stale;
    time_t now = time(NULL);
    if (st.last_ok_at > 0 && now >= st.last_ok_at) {
        long ago = (long)(now - st.last_ok_at);
        if (ago < 120) {
            snprintf(out, size, TR("%s%lds ago", "%s갱신 %ld초 전"), st.stale ? TR("Stale, ", "오래됨, ") : "", ago);
        } else {
            snprintf(out, size, TR("%s%ldm ago", "%s갱신 %ld분 전"), st.stale ? TR("Stale, ", "오래됨, ") : "", ago / 60);
        }
    } else if (st.state == API_STATE_SERVER_ERROR || st.state == API_STATE_NET_ERROR ||
               st.state == API_STATE_PARSE_ERROR) {
        *is_error = true;
        strlcpy(out, TR("Data unreachable", "데이터 연결 실패"), size);
    } else {
        out[0] = '\0';
    }
}

static void clock_tick(lv_timer_t *t)
{
    lv_subject_set_int(&ui_subj_time, (int32_t)time(NULL));
}

typedef struct {
    int32_t id;
    uint8_t data[];     // 이벤트 데이터 복사본
} ui_msg_t;

// 웹 설정 페이지에서 저장된 값 중 바로 적용할 수 있는 것(언어, 공항)을 반영한다.
// 기기 설정 화면이 열려 있으면 이전 값이 다시 저장되지 않도록 레이더 화면으로 돌아간다.
static void apply_web_settings(void)
{
    app_settings_t s;
    if (settings_load(&s) != ESP_OK) {
        return;
    }
    ui_settings_applied(&s);
    if (s.language == ui_lang_setting() && !ui_settings_is_open()) {
        return;
    }
    ui_lang_set(s.language);
    ui_show_home(LV_SCREEN_LOAD_ANIM_FADE_IN);
    lv_subject_notify(&ui_subj_time);      // 상태 표시줄 (언어)
    lv_subject_notify(&ui_subj_airport);
}

// LVGL 태스크에서 실행: subject 갱신 → observer 들이 화면을 다시 그림
static void apply_event(void *p)
{
    ui_msg_t *msg = p;
    const void *data = msg->data;
    switch (msg->id) {
    case APP_EVT_WIFI_CONNECTED:    lv_subject_set_int(&ui_subj_wifi, 1); break;
    case APP_EVT_WIFI_DISCONNECTED: lv_subject_set_int(&ui_subj_wifi, 0); break;
    case APP_EVT_WIFI_SCAN_DONE:    bump(&ui_subj_wifi_scan); break;
    case APP_EVT_TIME_SYNCED:       lv_subject_set_int(&ui_subj_time, (int32_t)time(NULL)); break;
    case APP_EVT_OTA_AVAILABLE:     ui_ota_popup_show((const ota_release_t *)data); break;
    case APP_EVT_OTA_PROGRESS:      ui_ota_popup_progress(*(const int *)data); break;
    case APP_EVT_OTA_DONE:          ui_ota_popup_done(*(const esp_err_t *)data); break;
    case APP_EVT_SETTINGS_CHANGED:  apply_web_settings(); break;
    case APP_EVT_AIRPORT_UPDATED: {
        // 기기에서 고른 공항은 net_worker 가 조회에 성공한 뒤 설정에 저장한다 → 저장된 코드를 다시 읽는다
        app_settings_t s;
        if (settings_load(&s) == ESP_OK) {
            ui_settings_applied(&s);
        }
        bump(&ui_subj_airport);
        ui_airport_input_result(true, 0);
        break;
    }
    case APP_EVT_AIRPORT_ERROR:
        ui_airport_input_result(false, *(const int *)data);
        bump(&ui_subj_api);
        break;
    case APP_EVT_AIRCRAFT_UPDATED:  bump(&ui_subj_aircraft); break;
    case APP_EVT_API_STATUS:        bump(&ui_subj_api); break;
    case APP_EVT_TILE_READY:        ui_map_tile_ready((const tile_ready_t *)data); break;
    default: break;
    }
    lv_free(msg);
}

// 기본 이벤트 루프 태스크에서 호출된다. 이 태스크는 스택이 작아 observer 가
// 위젯을 만드는 작업을 여기서 하면 넘칠 수 있으므로, LVGL 태스크로 넘겨서 처리한다.
static void on_app_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    size_t size = 0;
    switch (id) {
    case APP_EVT_WIFI_CONNECTED:
    case APP_EVT_WIFI_DISCONNECTED:
    case APP_EVT_WIFI_SCAN_DONE:
    case APP_EVT_TIME_SYNCED:
    case APP_EVT_AIRPORT_UPDATED:
    case APP_EVT_AIRCRAFT_UPDATED:
    case APP_EVT_API_STATUS:        break;
    case APP_EVT_AIRPORT_ERROR:     size = sizeof(int); break;
    case APP_EVT_TILE_READY:        size = sizeof(tile_ready_t); break;
    case APP_EVT_OTA_AVAILABLE:     size = sizeof(ota_release_t); break;
    case APP_EVT_OTA_PROGRESS:      size = sizeof(int); break;
    case APP_EVT_OTA_DONE:          size = sizeof(esp_err_t); break;
    case APP_EVT_SETTINGS_CHANGED:
        // 기기 설정 페이지는 스스로 적용하므로 웹에서 바뀐 경우만 처리한다
        if (!data || *(const app_settings_src_t *)data != APP_SETTINGS_SRC_WEB) {
            return;
        }
        break;
    default:
        return;   // UI → 서비스 요청 이벤트는 무시
    }

    if (!lvgl_port_lock(1000)) {
        ESP_LOGW(TAG, "LVGL lock timeout (event %" PRIi32 ")", id);
        return;
    }
    ui_msg_t *msg = lv_malloc(sizeof(ui_msg_t) + size);
    if (msg) {
        msg->id = id;
        if (size) {
            memcpy(msg->data, data, size);
        }
        lv_async_call(apply_event, msg);
    }
    lvgl_port_unlock();
}

// 회전 없음: LVGL 이 프레임버퍼 2개에 직접 그림 (tearing 방지)
// 회전 있음: PSRAM 부분 버퍼에 그린 뒤 RGB 드라이버가 회전하며 프레임버퍼 1개로 복사
#define ROTATED_BUF_LINES   60

uint8_t ui_board_num_fbs(ui_rotation_t rotation)
{
    return rotation == UI_ROTATION_0 ? 2 : 1;
}

static lv_display_rotation_t to_lv_rotation(ui_rotation_t r)
{
    switch (r) {
    case UI_ROTATION_90:  return LV_DISPLAY_ROTATION_90;
    case UI_ROTATION_180: return LV_DISPLAY_ROTATION_180;
    case UI_ROTATION_270: return LV_DISPLAY_ROTATION_270;
    default:              return LV_DISPLAY_ROTATION_0;
    }
}

esp_err_t ui_init(const board_handles_t *hw, const app_settings_t *settings)
{
    ESP_RETURN_ON_FALSE(hw && hw->lcd_panel && hw->touch && settings, ESP_ERR_INVALID_ARG, TAG, "hw");
    ui_rotation_t rotation = settings->rotation;

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 4;
    // 깊은 객체 트리 다시 그리기 + 캐시에 없는 한글 글리프를 Tiny TTF 로 그릴 때
    // (stb_truetype → LittleFS → flash 읽기) 약 7.7KB 까지 쓴다. 8KB 에서 넘친 적이 있어 여유를 둔다.
    // flash 를 읽으므로 PSRAM 스택은 쓸 수 없다.
    port_cfg.task_stack = 12 * 1024;
    port_cfg.task_affinity = 1;          // core 1: 렌더링 전용 (Wi-Fi 는 core 0)
    port_cfg.task_max_sleep_ms = 500;
    port_cfg.timer_period_ms = 5;
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl port init");

    s_rotation = rotation;
    bool rotated = rotation != UI_ROTATION_0;
    const lvgl_port_display_cfg_t disp_cfg = {
        .panel_handle = hw->lcd_panel,
        .buffer_size = rotated ? BOARD_LCD_H_RES * ROTATED_BUF_LINES : BOARD_LCD_H_RES * BOARD_LCD_V_RES,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_spiram = true,
            .swap_bytes = false,
            .direct_mode = !rotated,
        },
    };
    const lvgl_port_display_rgb_cfg_t rgb_cfg = {
        .flags = {
            .bb_mode = true,
            .avoid_tearing = !rotated,
        },
    };
    s_disp = lvgl_port_add_disp_rgb(&disp_cfg, &rgb_cfg);
    ESP_RETURN_ON_FALSE(s_disp, ESP_FAIL, TAG, "add rgb display");

    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = s_disp,
        .handle = hw->touch,
    };
    ESP_RETURN_ON_FALSE(lvgl_port_add_touch(&touch_cfg), ESP_FAIL, TAG, "add touch");

    ESP_RETURN_ON_FALSE(lvgl_port_lock(0), ESP_FAIL, TAG, "lock");
    // esp_lvgl_port 가 패널 swap/mirror 를 설정하고, LVGL 이 해상도와 터치 좌표를 함께 회전한다.
    lv_display_set_rotation(s_disp, to_lv_rotation(rotation));
    ui_fonts_init();
    ui_lang_set(settings->language);
    ui_theme_init(s_disp);
    subjects_init();
    strlcpy(s_airport, settings->airport_code, sizeof(s_airport));
    ui_status_bar_create();

    lv_obj_t *old = lv_screen_active();
    lv_screen_load(ui_radar_create());
    lv_obj_delete(old);

    lv_timer_create(clock_tick, 1000, NULL);
    lvgl_port_unlock();

    ESP_RETURN_ON_ERROR(esp_event_handler_register(APP_EVENT, ESP_EVENT_ANY_ID, on_app_event, NULL),
                        TAG, "event handler");

    // 첫 프레임이 그려진 뒤 백라이트를 켜서 부팅 직후 노이즈 화면을 감춘다.
    vTaskDelay(pdMS_TO_TICKS(100));
    board_backlight_set(true);
    if (lvgl_port_lock(1000)) {
        ui_screen_power_init();   // 화면 꺼짐 예약 (2초마다 확인)
        lvgl_port_unlock();
    }

    ESP_LOGI(TAG, "LVGL %d.%d.%d ready, rotation %d deg, language %s", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR,
             LVGL_VERSION_PATCH, rotation * 90, ui_lang() == APP_LANG_KO ? "ko" : "en");
    return ESP_OK;
}

void ui_show_home(lv_screen_load_anim_t anim)
{
    lv_screen_load_anim(ui_radar_create(), anim, 250, 0, true);
}

void ui_set_language(app_lang_t lang)
{
    if (!lvgl_port_lock(0)) {   // 재귀 mutex: LVGL 이벤트 콜백 안에서 호출해도 안전
        return;
    }
    ui_lang_set(lang);
    ui_show_home(LV_SCREEN_LOAD_ANIM_FADE_IN);       // 화면을 새 언어로 다시 만든다
    lv_subject_notify(&ui_subj_time);                 // 상태 표시줄 갱신
    lv_subject_notify(&ui_subj_airport);
    lvgl_port_unlock();
}
