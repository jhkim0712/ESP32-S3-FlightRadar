// 레이더 화면: 지도(map_view.c, 항공기 레이어 포함) + 왼쪽 위 항공기 수 + 상세 패널(detail_panel.c).

#include "ui_internal.h"

#include <stdio.h>
#include "app_state.h"

static void aircraft_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_obj_t *label = lv_observer_get_target_obj(o);
    if (lv_subject_get_int(s) == 0) {
        lv_label_set_text(label, TR("Waiting for aircraft data", "항공기 정보를 기다리는 중"));
        return;
    }
    const aircraft_snapshot_t *snap = app_state_aircraft_lock();
    int count = snap ? snap->count : 0;
    app_state_aircraft_unlock();
    lv_label_set_text_fmt(label, TR("%d aircraft", "항공기 %d대"), count);
}

lv_obj_t *ui_radar_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    int32_t w = lv_display_get_horizontal_resolution(lv_display_get_default());
    lv_obj_t *map = ui_map_create(scr, w, ui_content_height());
    lv_obj_set_pos(map, 0, UI_STATUS_BAR_H);

    lv_obj_t *count = ui_label(map, UI_FONT_S, UI_COLOR_TEXT, "");
    lv_obj_set_style_bg_color(count, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(count, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(count, 6, 0);
    lv_obj_set_style_radius(count, 6, 0);
    lv_obj_align(count, LV_ALIGN_TOP_LEFT, UI_GAP, UI_GAP);
    lv_subject_add_observer_obj(&ui_subj_aircraft, aircraft_cb, count, NULL);

    ui_detail_panel_create(map);   // 항공기를 탭하면 오른쪽에서 열림 (지도 위 다른 요소보다 위)
    return scr;
}
