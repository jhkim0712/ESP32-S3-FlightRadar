// LVGL UI 루트. 모든 LVGL 호출은 LVGL 태스크 또는 lvgl_port_lock() 안에서만 수행한다.
//
// 화면 구조
//   lv_layer_top : status_bar (Wi-Fi, 공항, 시각, 설정) + OTA 팝업
//   lv_screen    : radar (지도 + 항공기) | settings (설정 페이지)
#pragma once

#include "esp_err.h"
#include "board.h"
#include "app_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

// settings 의 rotation, language, airport_code 를 적용한다. app_main 에서 한 번 호출.
// 회전 0° 이면 board 를 프레임버퍼 2개로, 그 외에는 1개로 초기화해야 한다 (ui_board_num_fbs).
esp_err_t ui_init(const board_handles_t *hw, const app_settings_t *settings);
uint8_t   ui_board_num_fbs(ui_rotation_t rotation);
// 언어를 바꾸고 화면을 다시 만들어 바로 적용 (아무 태스크에서나, 내부에서 lvgl_port_lock)
void      ui_set_language(app_lang_t lang);

#ifdef __cplusplus
}
#endif
