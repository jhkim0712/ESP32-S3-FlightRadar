// 상태 표시줄: lv_layer_top 에 두어 화면이 바뀌어도 유지된다.
//   [Wi-Fi] [공항 코드 (+ 이름, 2단계)]            12:34:56 KST   [설정]
// 마지막 갱신 시각/크레딧(2·6단계), 공항 이름 탭 → 공항 입력 화면(5단계)은 이후 단계에서 추가한다.

#include "ui_internal.h"

#include <time.h>

static void wifi_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *icon = lv_observer_get_target_obj(o);
    lv_obj_set_style_text_color(icon, lv_subject_get_int(s) ? UI_COLOR_ACCENT : UI_COLOR_DIM, 0);
}

static void airport_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_label_set_text(lv_observer_get_target_obj(o), ui_airport_code());
}

static void time_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *label = lv_observer_get_target_obj(o);
    time_t now = lv_subject_get_int(s);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year + 1900 < 2025) {
        lv_label_set_text(label, TR("Waiting for time sync", "시간 동기화 대기 중"));
        return;
    }
    char buf[24];
    strftime(buf, sizeof(buf), "%H:%M:%S %Z", &tm);   // TZ=KST-9 → "12:34:56 KST"
    lv_label_set_text(label, buf);
}

static void on_settings_click(lv_event_t *e)
{
    ui_settings_open();
}

void ui_status_bar_create(void)
{
    lv_obj_t *bar = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), UI_STATUS_BAR_H);
    lv_obj_set_style_bg_color(bar, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, 16, 0);
    lv_obj_set_style_pad_column(bar, 16, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *wifi = ui_label(bar, UI_FONT_M, UI_COLOR_DIM, LV_SYMBOL_WIFI);
    lv_subject_add_observer_obj(&ui_subj_wifi, wifi_cb, wifi, NULL);

    lv_obj_t *airport = ui_label(bar, UI_FONT_M, UI_COLOR_TEXT, "");
    lv_obj_set_flex_grow(airport, 1);
    lv_label_set_long_mode(airport, LV_LABEL_LONG_MODE_DOTS);
    lv_subject_add_observer_obj(&ui_subj_airport, airport_cb, airport, NULL);

    lv_obj_t *clock = ui_label(bar, UI_FONT_M, UI_COLOR_TEXT, "");
    lv_subject_add_observer_obj(&ui_subj_time, time_cb, clock, NULL);

    lv_obj_t *gear = lv_button_create(bar);
    lv_obj_set_height(gear, UI_STATUS_BAR_H - 10);
    lv_obj_set_style_bg_color(gear, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_shadow_width(gear, 0, 0);
    lv_obj_add_event_cb(gear, on_settings_click, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_label(gear, UI_FONT_M, UI_COLOR_TEXT, LV_SYMBOL_SETTINGS));
}
