// 공항 입력 화면: 상태 표시줄의 공항 이름을 탭하면 레이더 화면 위(상태 표시줄 아래)를 덮어 연다.
//   [공항 코드 입력칸] [확인] [취소]  /  안내·오류 문구  /  최근 공항 버튼(최대 5개)  /  영문 대문자·숫자 키보드
// 확인 → 3–4자 영문/숫자 검사 → APP_EVT_REQ_SET_AIRPORT. net_worker 가 공항 표에서 찾으면 설정에 저장하고
// APP_EVT_AIRPORT_UPDATED(→ 닫힘, 지도가 그 공항으로 이동), 없으면 APP_EVT_AIRPORT_ERROR(→ 오류 문구, 이전 공항 유지).
// 최근 공항은 net_worker 가 조회에 성공할 때 NVS 에 저장한 목록(settings_get_recent_airports)이다.
// 레이더 화면의 자식이므로 화면이 다시 만들어지면(언어 변경, 설정 화면) 함께 닫힌다. 지도 상태는 그대로다.
// 모든 함수는 LVGL 태스크에서 호출한다.

#include "ui_internal.h"

#include <string.h>
#include "app_state.h"

static const char *const k_kb_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_OK, "\n",
    "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_CLOSE, "",
};
#define K_ 1                                  // 글자 키 폭
#define KS (LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2) // 기능 키 (폭 2)
static const lv_buttonmatrix_ctrl_t k_kb_ctrl[] = {
    K_, K_, K_, K_, K_, K_, K_, K_, K_, K_, KS,
    K_, K_, K_, K_, K_, K_, K_, K_, K_, K_,
    K_, K_, K_, K_, K_, K_, K_, K_, K_, KS,
    K_, K_, K_, K_, K_, K_, K_, KS,
};

static lv_obj_t *s_root, *s_ta, *s_msg, *s_ok;
static bool      s_waiting;          // 요청을 보내고 결과를 기다리는 중

static void set_msg(const char *text, lv_color_t color)
{
    lv_label_set_text(s_msg, text);
    lv_obj_set_style_text_color(s_msg, color, 0);
}

static void set_waiting(bool waiting)
{
    s_waiting = waiting;
    if (waiting) {
        lv_obj_add_state(s_ok, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_ok, LV_STATE_DISABLED);
    }
}

static void close_input(void)
{
    if (!s_root) {
        return;
    }
    lv_obj_delete_async(s_root);   // 버튼·키보드 이벤트 안에서 불리므로 나중에 지운다
    s_root = NULL;
    s_waiting = false;
}

static void submit(void)
{
    if (s_waiting) {
        return;
    }
    char code[5];
    if (!settings_normalize_airport(lv_textarea_get_text(s_ta), code)) {
        set_msg(TR("Enter a 3-letter IATA or 4-letter ICAO code", "IATA 3자 또는 ICAO 4자 코드를 입력하세요"),
                UI_COLOR_ALERT);
        return;
    }
    lv_textarea_set_text(s_ta, code);
    set_msg(TR("Looking up...", "찾는 중..."), UI_COLOR_DIM);
    set_waiting(true);
    app_event_post(APP_EVT_REQ_SET_AIRPORT, code, sizeof(code));
}

void ui_airport_input_result(bool ok, int reason)
{
    if (!s_root || !s_waiting) {
        return;
    }
    if (ok) {
        close_input();
        return;
    }
    set_waiting(false);
    set_msg(reason == 2 ? TR("Airport table file is missing", "공항 표 파일이 없습니다")
                        : TR("Airport not found", "공항 표에 없는 코드입니다"),
            UI_COLOR_ALERT);
}

// ---- 이벤트 ----

static void on_ok(lv_event_t *e)
{
    submit();
}

static void on_cancel(lv_event_t *e)
{
    close_input();
}

static void on_recent(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_textarea_set_text(s_ta, lv_label_get_text(lv_obj_get_child(btn, 0)));
    submit();
}

static void on_root_deleted(lv_event_t *e)
{
    if (lv_event_get_target(e) == s_root) {   // close_input 은 먼저 NULL 로 만든다
        s_root = NULL;
        s_waiting = false;
    }
}

// ---- 생성 ----

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_color_t bg, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 56);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_label(b, UI_FONT_M, UI_COLOR_TEXT, text));
    return b;
}

static lv_obj_t *flex_row(lv_obj_t *parent)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_set_style_pad_row(r, 8, 0);
    return r;
}

void ui_airport_input_open(void)
{
    if (s_root || ui_settings_is_open()) {
        return;
    }
    s_waiting = false;
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, LV_PCT(100), ui_content_height());
    lv_obj_set_pos(s_root, 0, UI_STATUS_BAR_H);
    lv_obj_set_style_bg_color(s_root, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_root, UI_GAP, 0);
    lv_obj_set_style_pad_row(s_root, 10, 0);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);   // 아래 지도로 탭이 가지 않게
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_root, on_root_deleted, LV_EVENT_DELETE, NULL);

    // [입력칸] [확인] [취소]
    lv_obj_t *top = flex_row(s_root);
    ui_label(top, UI_FONT_M, UI_COLOR_TEXT, TR("Airport", "공항"));
    s_ta = lv_textarea_create(top);
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_max_length(s_ta, 4);
    lv_textarea_set_accepted_chars(s_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    lv_textarea_set_placeholder_text(s_ta, "ICN / RKSI");
    lv_obj_set_style_text_font(s_ta, UI_FONT_L, 0);
    lv_obj_set_width(s_ta, 200);
    lv_obj_add_state(s_ta, LV_STATE_FOCUSED);   // 커서 표시
    s_ok = button(top, TR("OK", "확인"), UI_COLOR_ACCENT, on_ok);
    button(top, TR("Cancel", "취소"), UI_COLOR_CARD_ALT, on_cancel);

    s_msg = ui_label(s_root, UI_FONT_S, UI_COLOR_DIM,
                     TR("IATA (ICN) or ICAO (RKSI) code", "IATA(ICN) 또는 ICAO(RKSI) 코드"));

    // 최근 공항
    recent_airports_t recent;
    settings_get_recent_airports(&recent);
    if (recent.code[0][0]) {
        lv_obj_t *row = flex_row(s_root);
        ui_label(row, UI_FONT_S, UI_COLOR_DIM, TR("Recent", "최근"));
        for (int i = 0; i < SETTINGS_RECENT_AIRPORTS && recent.code[i][0]; i++) {
            button(row, recent.code[i], UI_COLOR_CARD_ALT, on_recent);
        }
    }

    lv_obj_t *kb = lv_keyboard_create(s_root);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, k_kb_map, k_kb_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_keyboard_set_textarea(kb, s_ta);
    lv_obj_set_width(kb, LV_PCT(100));
    lv_obj_set_flex_grow(kb, 1);
    lv_obj_add_event_cb(kb, on_ok, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, on_cancel, LV_EVENT_CANCEL, NULL);
}
