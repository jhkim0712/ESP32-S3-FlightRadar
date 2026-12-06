// ui 컴포넌트 내부 공유 선언. 모든 함수는 LVGL 태스크 또는 lvgl_port_lock() 안에서만 호출한다.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "lvgl.h"
#include "esp_err.h"
#include "app_storage.h"
#include "app_types.h"
#include "ota.h"
#include "tile_cache.h"

#define UI_STATUS_BAR_H     48
#define UI_GAP              12

// 본문 글꼴: 한글 TTF(Tiny TTF, /storage/fonts) → 없으면 Montserrat. LV_SYMBOL_* 기호는
// 한글 폰트의 fallback 으로 연결한 Montserrat 에서 그린다.
extern const lv_font_t *ui_font_s, *ui_font_m, *ui_font_l;
#define UI_FONT_S           (ui_font_s)
#define UI_FONT_M           (ui_font_m)
#define UI_FONT_L           (ui_font_l)
#define UI_FONT_XL          (&lv_font_montserrat_48)

// ---- 언어 ----
app_lang_t ui_lang(void);       // 한글 폰트가 없으면 항상 APP_LANG_EN
app_lang_t ui_lang_setting(void);   // 설정값 그대로 (폰트 유무와 무관)
#define TR(en, ko)          (ui_lang() == APP_LANG_KO ? (ko) : (en))
// 날짜: long_form = "2026년 9월 23일 수요일" / "Wednesday, 23 September 2026"
//       short     = "9월 23일 (수)"          / "Wed 23 Sep"
void ui_fmt_date(char *buf, size_t size, const struct tm *tm, bool long_form);

#define UI_COLOR_BG         lv_color_hex(0x0E1116)
#define UI_COLOR_CARD       lv_color_hex(0x1A1F27)
#define UI_COLOR_CARD_ALT   lv_color_hex(0x242A33)
#define UI_COLOR_TEXT       lv_color_hex(0xE6EDF3)
#define UI_COLOR_DIM        lv_color_hex(0x8B949E)
#define UI_COLOR_ACCENT     lv_color_hex(0x3DA9FC)
#define UI_COLOR_WARM       lv_color_hex(0xFFB000)
#define UI_COLOR_ALERT      lv_color_hex(0xFF5B5B)

// 항공기 아이콘 (고도별)
#define UI_COLOR_AC_GROUND  lv_color_hex(0x9AA4AE)
#define UI_COLOR_AC_LOW     lv_color_hex(0x3FD27A)      // < 10,000 ft
#define UI_COLOR_AC_MID     lv_color_hex(0xF2C94C)      // < 25,000 ft
#define UI_COLOR_AC_HIGH    lv_color_hex(0x56B4FF)      // 그 이상
#define UI_AC_ALT_LOW_FT    10000
#define UI_AC_ALT_MID_FT    25000

// ---- 데이터 subject (LVGL observer). 서비스 이벤트 → ui_core 가 갱신 ----
extern lv_subject_t ui_subj_time;       // int: epoch seconds (1초마다)
extern lv_subject_t ui_subj_wifi;       // int: 0/1 (IP 는 app_state_get_ip)
extern lv_subject_t ui_subj_wifi_scan;  // int: 스캔 완료 카운터 → app_state_get_wifi_scan()
extern lv_subject_t ui_subj_airport;    // int: 공항 변경 카운터 → ui_airport_code(), app_state_get_airport()
extern lv_subject_t ui_subj_aircraft;   // int: 항공기 스냅샷 교체 카운터 → app_state_aircraft_lock()
extern lv_subject_t ui_subj_api;        // int: API 상태 변경 카운터 → app_state_get_api_status()

// ---- theme / 공통 ----
void      ui_fonts_init(void);                          // 한글 TTF 로드 (LVGL lock 안에서)
void      ui_theme_init(lv_display_t *disp);
void      ui_lang_set(app_lang_t lang);
lv_obj_t *ui_screen_create(void);                       // 상태 표시줄 아래 영역을 쓰는 빈 화면
lv_obj_t *ui_card_create(lv_obj_t *parent);
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text);
bool      ui_is_portrait(void);
int32_t   ui_content_height(void);                      // 화면 높이 - 상태 표시줄
void      ui_free_user_data_on_delete(lv_obj_t *obj);   // obj 삭제 시 user_data 를 lv_free

// ---- 상태 ----
const char *ui_airport_code(void);                      // 현재 공항 코드 (설정값)
// 상태 표시줄 공항 표시용: "RKSI 인천국제공항" (공항 정보가 아직 없거나 다른 공항이면 코드만)
void      ui_airport_title(char *out, size_t size);
// API 상태를 한 줄로 (예: "갱신 3초 전", "API 키 확인"). 정상이고 데이터가 없으면 빈 문자열
void      ui_api_status_text(char *out, size_t size, bool *is_error);
// 저장된 설정 중 바로 적용할 수 있는 것(공항)을 반영한다. 언어는 ui_set_language.
void      ui_settings_applied(const app_settings_t *s);

// ---- 폴링 일시 정지 / 화면 꺼짐 예약 ----
// 설정 화면이 열리거나 닫힐 때, 화면이 꺼지거나 켜질 때 호출 → 바뀌었으면 APP_EVT_REQ_PAUSE
void      ui_pause_update(void);
// screen_power.c: 화면 꺼짐 예약 시간 안이면 백라이트를 끄고(폴링도 멈춤) 터치하면 잠시 켠다.
void      ui_screen_power_init(void);                    // 백라이트를 켠 뒤 (LVGL lock 안에서)
void      ui_screen_power_apply(const app_settings_t *s);   // 설정 바뀜 → 바로 다시 판단
bool      ui_screen_is_off(void);

// ---- 화면 / 오버레이 ----
lv_obj_t *ui_radar_create(void);                        // 레이더(지도) 화면
void      ui_show_home(lv_screen_load_anim_t anim);    // 레이더 화면을 새로 만들어 표시
void      ui_settings_open(void);
bool      ui_settings_is_open(void);
ui_rotation_t ui_active_rotation(void);                 // 이번 부팅에 적용된 회전
void      ui_status_bar_create(void);
void      ui_status_notice(const char *text, uint32_t ms);  // 상태 표시줄에 ms 동안 알림 (API 상태 대신)
// 지도 뷰 (map_view.c): parent 안에 w x h 지도를 만든다. 지도 중심·줌은 화면을 다시 만들어도 유지된다.
lv_obj_t *ui_map_create(lv_obj_t *parent, int32_t w, int32_t h);
void      ui_map_tile_ready(const tile_ready_t *r);     // APP_EVT_TILE_READY

// 지도 투영: 줌 0 월드 픽셀 (wx0, wy0) → 지도 뷰 안의 화면 좌표 = wx0 * scale - ox (경도 방향은 world 로 감싼다)
typedef struct {
    int     zoom;
    double  scale;          // 2^zoom
    double  cx, cy;         // 화면 중심의 월드 픽셀 (줌 zoom)
    double  world;          // 줌 zoom 의 월드 폭 (px)
    int32_t w, h;           // 지도 뷰 크기
    bool    moving;         // 드래그 중 (무거운 그리기는 생략)
} ui_map_proj_t;
bool      ui_map_projection(ui_map_proj_t *p);         // 지도 화면이 없으면 false
void      ui_map_project(const ui_map_proj_t *p, double wx0, double wy0, float *sx, float *sy);

// 항공기 레이어 (aircraft_layer.c): 지도 뷰(parent) 안에 객체 풀을 만든다. 추적 표는 화면을 다시 만들어도 유지된다.
void      ui_aircraft_layer_create(lv_obj_t *parent, int32_t w, int32_t h);
void      ui_aircraft_layout(void);                     // 지도가 움직였을 때 (map_view relayout)
void      ui_aircraft_set_trails(bool show);
// 지도 탭 (지도 뷰 좌표). 아이콘 근처면 그 항공기를 선택하고 true. 빈 곳이면 선택을 풀고 false
bool      ui_aircraft_tap(int32_t x, int32_t y);
void      ui_aircraft_select(const char *hex);          // NULL = 선택 해제 (상세 패널도 닫힘)

// 지도 오른쪽을 가리는 폭 (상세 패널). 버튼과 출처 표기를 그만큼 왼쪽으로 옮긴다
void      ui_map_set_right_inset(int32_t px);

// 상세 패널 (detail_panel.c): 지도 뷰(parent) 오른쪽에서 밀려 나오는 폭 UI_DETAIL_W 패널
#define UI_DETAIL_W         260
void      ui_detail_panel_create(lv_obj_t *parent);
// 선택한 항공기의 새 데이터. a == NULL: 응답에서 빠짐 (마지막 데이터를 "수신 끊김"으로 유지)
void      ui_detail_panel_show(const aircraft_t *a, bool faded);
void      ui_detail_panel_hide(void);

// 공항 입력 화면 (page_airport_input.c): 상태 표시줄의 공항 이름을 탭하면 레이더 화면 위에 연다
void      ui_airport_input_open(void);
void      ui_airport_input_result(bool ok, int reason);  // APP_EVT_AIRPORT_UPDATED / _ERROR (reason: airport_db_result_t)
// 고도별 아이콘 색 (ui_theme.c): 지상 회색, <10,000ft 초록, <25,000ft 노랑, 그 이상 파랑. 비상이면 빨강
lv_color_t ui_aircraft_color(const aircraft_t *a);
void      ui_ota_popup_show(const ota_release_t *rel);
void      ui_ota_popup_progress(int percent);
void      ui_ota_popup_done(esp_err_t result);
