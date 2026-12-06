// 화면 꺼짐 예약: 설정의 시간대(screen_off_start/end, 현지 시각) 안이면 백라이트를 끄고 항공기 폴링을 멈춘다.
//   - 시간 동기화 전에는 끄지 않는다 (시각을 모름).
//   - 꺼져 있을 때 화면을 터치하면 켜지고, 마지막 터치 후 WAKE_MS 동안 켜져 있다가 다시 꺼진다.
//     꺼진 동안의 첫 터치는 lv_layer_sys 의 투명 막이 받아서 아래 버튼이 눌리지 않는다.
//   - 백라이트는 ON/OFF 만 된다 (밝기 조절 불가). LVGL 은 계속 돈다.
// 모든 함수는 LVGL 태스크에서 호출한다.

#include "ui_internal.h"

#include <time.h>
#include "board.h"

#define CHECK_MS        2000
#define WAKE_MS         (2 * 60 * 1000)     // 터치로 깨운 뒤 켜 두는 시간

static bool      s_enabled;
static int16_t   s_start_min, s_end_min;
static bool      s_off;                      // 지금 예약 때문에 꺼져 있음
static lv_obj_t *s_blocker;

bool ui_screen_is_off(void)
{
    return s_off;
}

static bool in_window(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year + 1900 < 2025) {
        return false;   // 시간 동기화 전
    }
    return settings_screen_off_at(s_enabled, s_start_min, s_end_min, tm.tm_hour * 60 + tm.tm_min);
}

static void set_off(bool off)
{
    if (off == s_off) {
        return;
    }
    s_off = off;
    if (off) {
        lv_obj_remove_flag(s_blocker, LV_OBJ_FLAG_HIDDEN);
        board_backlight_set(false);
    } else {
        lv_obj_add_flag(s_blocker, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(lv_screen_active());
        board_backlight_set(true);
    }
    ui_pause_update();
}

static void evaluate(void)
{
    // 예약 시간 안이고, 최근 WAKE_MS 동안 터치가 없으면 끈다
    set_off(in_window() && lv_display_get_inactive_time(NULL) >= WAKE_MS);
}

static void check_cb(lv_timer_t *t)
{
    evaluate();
}

static void on_blocker_pressed(lv_event_t *e)
{
    set_off(false);   // 터치 = 활동 → 이후 WAKE_MS 동안 켜져 있다
}

void ui_screen_power_apply(const app_settings_t *s)
{
    s_enabled = s->screen_off_enabled;
    s_start_min = s->screen_off_start_min;
    s_end_min = s->screen_off_end_min;
    if (s_blocker) {
        evaluate();
    }
}

void ui_screen_power_init(void)
{
    s_blocker = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_blocker);
    lv_obj_set_size(s_blocker, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(s_blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_blocker, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_blocker, on_blocker_pressed, LV_EVENT_PRESSED, NULL);
    lv_timer_create(check_cb, CHECK_MS, NULL);
}
