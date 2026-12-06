// 상세 패널: 선택한 항공기의 정보를 지도 오른쪽에서 밀려 나오는 폭 UI_DETAIL_W 패널에 보여 준다.
//   콜사인, 항공사, 기종, 등록번호, ICAO 주소, 고도(ft·m), 속도(kt·km/h), 상승률, 방위, 스쿽, 비상 상태, 위치 출처, 마지막 수신
// 스쿽 7500/7600/7700 또는 비상 상태면 빨간색으로 강조한다.
// 응답에서 빠진 항공기는 마지막 데이터를 "수신 끊김"과 함께 유지한다 (다시 오면 이어서 갱신).
// 패널이 열리면 지도 버튼과 출처 표기를 패널 왼쪽으로 옮긴다 (ui_map_set_right_inset).
// 모든 함수는 LVGL 태스크에서 호출한다.

#include "ui_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ac_track.h"

#define SLIDE_MS    200

enum {
    ROW_AIRLINE, ROW_TYPE, ROW_REG, ROW_HEX, ROW_ALT, ROW_SPEED, ROW_VRATE, ROW_TRACK,
    ROW_SQUAWK, ROW_EMERGENCY, ROW_SOURCE, ROW_SEEN, ROW_COUNT,
};

static lv_obj_t  *s_panel, *s_title;
static lv_obj_t  *s_vals[ROW_COUNT];
static int32_t    s_parent_w;
static bool       s_open;
static aircraft_t s_ac;             // 마지막으로 받은 데이터
static bool       s_lost;           // 응답에서 빠짐 (반투명 중이거나 표에서 지워짐)

// ---- 형식 ----

// 1234567 → "1,234,567"
static void fmt_thousands(char *out, size_t size, long v)
{
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%ld", v < 0 ? -v : v);
    size_t len = strlen(tmp), o = 0;
    if (v < 0 && o + 1 < size) {
        out[o++] = '-';
    }
    for (size_t i = 0; i < len && o + 1 < size; i++) {
        if (i > 0 && (len - i) % 3 == 0 && o + 1 < size) {
            out[o++] = ',';
        }
        if (o + 1 < size) {
            out[o++] = tmp[i];
        }
    }
    out[o] = '\0';
}

static const char *or_dash(const char *s)
{
    return s && s[0] ? s : "-";
}

static void set_val(int row, const char *text)
{
    lv_label_set_text(s_vals[row], text);
}

static void update_seen(void)
{
    char buf[48];
    time_t now = time(NULL);
    if (s_ac.ts_utc > 0 && now >= s_ac.ts_utc && now - s_ac.ts_utc < 24 * 3600) {
        long ago = (long)(now - s_ac.ts_utc);
        if (ago < 120) {
            snprintf(buf, sizeof(buf), TR("%lds ago", "%ld초 전"), ago);
        } else {
            snprintf(buf, sizeof(buf), TR("%ldm ago", "%ld분 전"), ago / 60);
        }
    } else {
        strlcpy(buf, "-", sizeof(buf));
    }
    if (s_lost) {
        strlcat(buf, TR(" (lost)", " (수신 끊김)"), sizeof(buf));
    }
    set_val(ROW_SEEN, buf);
    lv_obj_set_style_text_color(s_vals[ROW_SEEN], s_lost ? UI_COLOR_WARM : UI_COLOR_TEXT, 0);
}

static void fill(void)
{
    const aircraft_t *a = &s_ac;
    char buf[48], n1[16], n2[16];
    bool emergency = ac_is_emergency(a);

    lv_label_set_text(s_title, a->callsign[0] ? a->callsign : a->reg[0] ? a->reg : a->hex);
    lv_obj_set_style_text_color(s_title, emergency ? UI_COLOR_ALERT : UI_COLOR_TEXT, 0);
    lv_obj_set_style_border_color(s_panel, emergency ? UI_COLOR_ALERT : UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_border_width(s_panel, emergency ? 3 : 1, 0);

    set_val(ROW_AIRLINE, or_dash(a->operator_icao));
    set_val(ROW_TYPE, or_dash(a->type));
    set_val(ROW_REG, or_dash(a->reg));
    for (size_t i = 0; i < sizeof(buf) - 1 && a->hex[i]; i++) {   // ICAO 주소는 대문자로
        buf[i] = (char)((a->hex[i] >= 'a' && a->hex[i] <= 'z') ? a->hex[i] - 32 : a->hex[i]);
        buf[i + 1] = '\0';
    }
    set_val(ROW_HEX, a->hex[0] ? buf : "-");

    if (a->on_ground) {
        set_val(ROW_ALT, TR("Ground", "지상"));
    } else {
        fmt_thousands(n1, sizeof(n1), a->alt_ft);
        fmt_thousands(n2, sizeof(n2), (long)(a->alt_ft * 0.3048 + (a->alt_ft >= 0 ? 0.5 : -0.5)));
        snprintf(buf, sizeof(buf), "%s ft (%s m)", n1, n2);
        set_val(ROW_ALT, buf);
    }
    snprintf(buf, sizeof(buf), "%d kt (%d km/h)", a->gspeed_kt, (int)(a->gspeed_kt * 1.852 + 0.5));
    set_val(ROW_SPEED, buf);
    fmt_thousands(n1, sizeof(n1), a->vspeed_fpm);
    snprintf(buf, sizeof(buf), "%s%s ft/min", a->vspeed_fpm > 0 ? "+" : "", n1);
    set_val(ROW_VRATE, buf);
    if (a->has_track) {
        snprintf(buf, sizeof(buf), "%03d\xC2\xB0", a->track_deg);
        set_val(ROW_TRACK, buf);
    } else {
        set_val(ROW_TRACK, "-");
    }
    set_val(ROW_SQUAWK, or_dash(a->squawk));
    if (!a->emergency[0] || strcmp(a->emergency, "none") == 0) {
        set_val(ROW_EMERGENCY, emergency ? TR("Squawk", "스쿽 비상 코드") : TR("None", "없음"));
    } else {
        set_val(ROW_EMERGENCY, a->emergency);
    }
    lv_color_t c = emergency ? UI_COLOR_ALERT : UI_COLOR_TEXT;
    lv_obj_set_style_text_color(s_vals[ROW_SQUAWK], c, 0);
    lv_obj_set_style_text_color(s_vals[ROW_EMERGENCY], c, 0);
    set_val(ROW_SOURCE, or_dash(a->source));
    update_seen();
}

// ---- 열기 / 닫기 ----

static void anim_x(void *obj, int32_t v)
{
    lv_obj_set_x(obj, v);
}

static void anim_hidden_done(lv_anim_t *a)
{
    if (!s_open && s_panel) {
        lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static void slide(bool open)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, anim_x);
    lv_anim_set_values(&a, lv_obj_get_x(s_panel), open ? s_parent_w - UI_DETAIL_W : s_parent_w);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (!open) {
        lv_anim_set_completed_cb(&a, anim_hidden_done);
    }
    lv_anim_delete(s_panel, anim_x);
    lv_anim_start(&a);
}

void ui_detail_panel_show(const aircraft_t *a, bool faded)
{
    if (!s_panel) {
        return;
    }
    if (a) {
        bool other = strcmp(a->hex, s_ac.hex) != 0;
        s_ac = *a;
        s_lost = faded;
        if (other) {
            lv_obj_scroll_to_y(s_panel, 0, LV_ANIM_OFF);
        }
    } else {
        s_lost = true;   // 표에서 지워짐: 마지막 데이터 유지
    }
    fill();
    if (!s_open) {
        s_open = true;
        lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_panel);
        slide(true);
        ui_map_set_right_inset(UI_DETAIL_W);
    }
}

void ui_detail_panel_hide(void)
{
    if (!s_panel || !s_open) {
        return;
    }
    s_open = false;
    slide(false);
    ui_map_set_right_inset(0);
}

static void on_close(lv_event_t *e)
{
    ui_aircraft_select(NULL);   // 선택 링도 지운다 → ui_detail_panel_hide
}

static void time_cb(lv_observer_t *o, lv_subject_t *s)
{
    if (s_open) {
        update_seen();
    }
}

static void on_panel_deleted(lv_event_t *e)
{
    lv_anim_delete(s_panel, anim_x);
    s_panel = NULL;
    s_open = false;
    memset(&s_ac, 0, sizeof(s_ac));
}

// ---- 생성 ----

static lv_obj_t *info_row(lv_obj_t *parent, const char *name)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    ui_label(r, UI_FONT_S, UI_COLOR_DIM, name);
    lv_obj_t *v = ui_label(r, UI_FONT_S, UI_COLOR_TEXT, "-");
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_flex_grow(v, 1);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_WRAP);
    return v;
}

void ui_detail_panel_create(lv_obj_t *parent)
{
    lv_obj_update_layout(parent);
    s_parent_w = lv_obj_get_width(parent);
    s_open = false;
    memset(&s_ac, 0, sizeof(s_ac));

    s_panel = lv_obj_create(parent);
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, UI_DETAIL_W, lv_obj_get_height(parent));
    lv_obj_set_pos(s_panel, s_parent_w, 0);
    lv_obj_set_style_bg_color(s_panel, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_90, 0);
    lv_obj_set_style_border_side(s_panel, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_color(s_panel, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_border_width(s_panel, 1, 0);
    lv_obj_set_style_pad_all(s_panel, UI_GAP, 0);
    lv_obj_set_style_pad_row(s_panel, 8, 0);
    lv_obj_set_flex_flow(s_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_panel, LV_DIR_VER);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);   // 패널 위 탭·드래그가 지도로 가지 않게
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_panel, on_panel_deleted, LV_EVENT_DELETE, NULL);

    // 머리: 콜사인 + [X]
    lv_obj_t *head = lv_obj_create(s_panel);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_title = ui_label(head, UI_FONT_L, UI_COLOR_TEXT, "");
    lv_obj_t *close = lv_button_create(head);
    lv_obj_set_size(close, 44, 44);
    lv_obj_set_style_bg_color(close, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_shadow_width(close, 0, 0);
    lv_obj_add_event_cb(close, on_close, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_label(close, UI_FONT_M, UI_COLOR_TEXT, LV_SYMBOL_CLOSE));

    s_vals[ROW_AIRLINE]   = info_row(s_panel, TR("Airline", "항공사"));
    s_vals[ROW_TYPE]      = info_row(s_panel, TR("Type", "기종"));
    s_vals[ROW_REG]       = info_row(s_panel, TR("Registration", "등록번호"));
    s_vals[ROW_HEX]       = info_row(s_panel, TR("ICAO address", "ICAO 주소"));
    s_vals[ROW_ALT]       = info_row(s_panel, TR("Altitude", "고도"));
    s_vals[ROW_SPEED]     = info_row(s_panel, TR("Ground speed", "속도"));
    s_vals[ROW_VRATE]     = info_row(s_panel, TR("Vertical rate", "상승률"));
    s_vals[ROW_TRACK]     = info_row(s_panel, TR("Track", "방위"));
    s_vals[ROW_SQUAWK]    = info_row(s_panel, TR("Squawk", "스쿽"));
    s_vals[ROW_EMERGENCY] = info_row(s_panel, TR("Emergency", "비상 상태"));
    s_vals[ROW_SOURCE]    = info_row(s_panel, TR("Position source", "위치 출처"));
    s_vals[ROW_SEEN]      = info_row(s_panel, TR("Last seen", "마지막 수신"));

    lv_subject_add_observer_obj(&ui_subj_time, time_cb, s_panel, NULL);
}
