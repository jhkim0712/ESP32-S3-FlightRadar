// 상태 표시줄: lv_layer_top 에 두어 화면이 바뀌어도 유지된다.
//   [Wi-Fi] RKSI 인천국제공항      갱신 3초 전   12:34:56 KST   [설정]
// API 상태 칸은 시계 tick(1초)과 API 상태 이벤트 때 다시 쓴다. 오류는 빨간색.
// 공항 이름 탭 → 공항 입력 화면 (page_airport_input.c).

#include "ui_internal.h"

#include <string.h>
#include <time.h>

static void wifi_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *icon = lv_observer_get_target_obj(o);
    lv_obj_set_style_text_color(icon, lv_subject_get_int(s) ? UI_COLOR_ACCENT : UI_COLOR_DIM, 0);
}

static void airport_cb(lv_observer_t *o, lv_subject_t *s)
{
    char buf[80];
    ui_airport_title(buf, sizeof(buf));
    lv_label_set_text(lv_observer_get_target_obj(o), buf);
}

// ui_subj_api 와 ui_subj_time 두 subject 에 붙는다 ("n초 전" 은 매초 바뀜)
static char     s_notice[48];
static uint32_t s_notice_until;

void ui_status_notice(const char *text, uint32_t ms)
{
    strlcpy(s_notice, text, sizeof(s_notice));
    s_notice_until = lv_tick_get() + ms;
    lv_subject_notify(&ui_subj_api);
}

static void api_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *label = lv_observer_get_target_obj(o);
    if (s_notice[0] && (int32_t)(s_notice_until - lv_tick_get()) > 0) {
        lv_label_set_text(label, s_notice);   // 잠깐 보여 주는 알림이 상태 문구보다 우선
        lv_obj_set_style_text_color(label, UI_COLOR_WARM, 0);
        return;
    }
    s_notice[0] = '\0';
    char buf[48];
    bool err = false;
    ui_api_status_text(buf, sizeof(buf), &err);
    lv_label_set_text(label, buf);
    lv_obj_set_style_text_color(label, err ? UI_COLOR_ALERT : UI_COLOR_DIM, 0);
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

static void on_airport_click(lv_event_t *e)
{
    ui_airport_input_open();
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
    lv_obj_add_flag(airport, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(airport, 10);
    lv_obj_add_event_cb(airport, on_airport_click, LV_EVENT_CLICKED, NULL);
    lv_subject_add_observer_obj(&ui_subj_airport, airport_cb, airport, NULL);

    lv_obj_t *api = ui_label(bar, UI_FONT_S, UI_COLOR_DIM, "");
    lv_subject_add_observer_obj(&ui_subj_api, api_cb, api, NULL);
    lv_subject_add_observer_obj(&ui_subj_time, api_cb, api, NULL);

    lv_obj_t *clock = ui_label(bar, UI_FONT_M, UI_COLOR_TEXT, "");
    lv_subject_add_observer_obj(&ui_subj_time, time_cb, clock, NULL);

    lv_obj_t *gear = lv_button_create(bar);
    lv_obj_set_height(gear, UI_STATUS_BAR_H - 10);
    lv_obj_set_style_bg_color(gear, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_shadow_width(gear, 0, 0);
    lv_obj_add_event_cb(gear, on_settings_click, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_label(gear, UI_FONT_M, UI_COLOR_TEXT, LV_SYMBOL_SETTINGS));
}
