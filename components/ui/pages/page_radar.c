// 레이더 화면: 지도(타일) + 항공기 레이어 + 상세 패널.
// 2단계: 공항 정보와 받은 항공기 수만 보여 준다 (FR24 연결 확인용). 지도는 3단계, 항공기는 4단계에서 채운다.

#include "ui_internal.h"

#include <stdio.h>
#include "app_state.h"

static void airport_cb(lv_observer_t *o, lv_subject_t *s)
{
    char buf[80];
    ui_airport_title(buf, sizeof(buf));
    lv_label_set_text(lv_observer_get_target_obj(o), buf);
}

static void runway_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *label = lv_observer_get_target_obj(o);
    airport_t *a = lv_malloc(sizeof(airport_t));
    if (!a) {
        return;
    }
    app_state_get_airport(a);
    if (a->valid) {
        lv_label_set_text_fmt(label, "%.4f, %.4f  ·  %d ft  ·  %s %d", a->lat, a->lon, (int)a->elevation_ft,
                              TR("runway ends", "활주로 끝"), a->runway_count);
    } else {
        lv_label_set_text(label, "");
    }
    lv_free(a);
}

static void aircraft_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *label = lv_observer_get_target_obj(o);
    const aircraft_snapshot_t *snap = app_state_aircraft_lock();
    int count = snap ? snap->count : 0;
    char first[3][12] = { "", "", "" };
    for (int i = 0; snap && i < count && i < 3; i++) {
        const aircraft_t *ac = &snap->items[i];
        snprintf(first[i], sizeof(first[i]), "%s", ac->flight[0] ? ac->flight : ac->callsign);
    }
    app_state_aircraft_unlock();
    if (lv_subject_get_int(s) == 0) {
        lv_label_set_text(label, TR("Waiting for aircraft data", "항공기 정보를 기다리는 중"));
        return;
    }
    lv_label_set_text_fmt(label, TR("%d aircraft  %s %s %s", "항공기 %d대  %s %s %s"), count, first[0], first[1],
                          first[2]);
}

lv_obj_t *ui_radar_create(void)
{
    lv_obj_t *scr = ui_screen_create();

    lv_obj_t *area = lv_obj_create(scr);
    lv_obj_remove_style_all(area);
    lv_obj_set_size(area, LV_PCT(100), ui_content_height());
    lv_obj_set_y(area, UI_STATUS_BAR_H);
    lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(area, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(area, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(area, 8, 0);

    lv_obj_t *name = ui_label(area, UI_FONT_L, UI_COLOR_ACCENT, "");
    lv_subject_add_observer_obj(&ui_subj_airport, airport_cb, name, NULL);
    lv_obj_t *info = ui_label(area, UI_FONT_S, UI_COLOR_DIM, "");
    lv_subject_add_observer_obj(&ui_subj_airport, runway_cb, info, NULL);
    lv_obj_t *ac = ui_label(area, UI_FONT_M, UI_COLOR_TEXT, "");
    lv_subject_add_observer_obj(&ui_subj_aircraft, aircraft_cb, ac, NULL);
    ui_label(area, UI_FONT_S, UI_COLOR_DIM, TR("Map comes in the next step", "지도는 다음 단계에서 표시됩니다"));
    return scr;
}
