// 레이더 화면: 지도(타일) + 항공기 레이어 + 상세 패널.
// 1단계: 빈 화면 (공항 코드와 안내 문구만). 지도는 3단계, 항공기는 4단계에서 채운다.

#include "ui_internal.h"

static void airport_cb(lv_observer_t *o, lv_subject_t *s)
{
    lv_label_set_text(lv_observer_get_target_obj(o), ui_airport_code());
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

    lv_obj_t *code = ui_label(area, UI_FONT_XL, UI_COLOR_ACCENT, "");
    lv_subject_add_observer_obj(&ui_subj_airport, airport_cb, code, NULL);
    ui_label(area, UI_FONT_M, UI_COLOR_DIM, TR("Radar map is not available yet", "레이더 지도는 아직 준비되지 않았습니다"));
    return scr;
}
