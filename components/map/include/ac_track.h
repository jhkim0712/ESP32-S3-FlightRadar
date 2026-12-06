// 항공기 추적 표: 폴링 스냅샷을 hex(ICAO 주소) 기준으로 이어 붙여 외삽 위치, 항적, 사라짐(반투명) 상태를 관리한다.
// 순수 C (LVGL·ESP-IDF 에 의존하지 않음) → test/ 에서 단위 테스트.
// 시각은 호출자가 주는 단조 증가 ms (lv_tick_get 등). 32비트 랩어라운드를 허용한다.
// 위치는 줌 0 의 "월드 픽셀"(geo.h, 0..256)로 보관한다. 줌 z 화면 좌표 = 값 * 2^z - 화면 원점.
// 스레드 안전성: 내부 잠금 없음. 한 표는 한 태스크(UI 는 LVGL 태스크)에서만 쓴다.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AC_TRACK_MAX        APP_MAX_AIRCRAFT    // 표의 칸 수 (스냅샷 최대 크기와 같게: 새 항공기 자리는 사라지는 중인 칸을 비워 만든다)
#define AC_TRAIL_MAX        20                  // 항적 점 수 (폴링마다 1점)
#define AC_FADE_POLLS       2                   // 응답에서 빠진 뒤 반투명으로 남겨 두는 폴링 횟수
#define AC_EXTRAP_MAX_S     60                  // 이보다 오래 외삽하지 않는다 (데이터가 끊기면 그 자리에 멈춤)

typedef struct {
    float x, y;                 // 줌 0 월드 픽셀
} ac_point_t;

typedef struct {
    bool        used;
    uint8_t     missed;         // 0 = 마지막 스냅샷에 있음, 1..AC_FADE_POLLS = 사라지는 중 (반투명)
    aircraft_t  ac;             // 마지막으로 받은 데이터
    uint32_t    base_ms;        // ac.lat/lon 을 수신기가 받은 시각 (호출자 시계 기준)
    double      x0, y0;         // 외삽한 현재 위치 (ac_track_predict 가 갱신)
    uint8_t     trail_len;
    uint8_t     trail_head;     // 다음에 쓸 칸 (링 버퍼)
    ac_point_t  trail[AC_TRAIL_MAX];   // 받은 실제 위치들
} ac_entry_t;

typedef struct {
    ac_entry_t e[AC_TRACK_MAX];
} ac_table_t;

void ac_track_reset(ac_table_t *t);

// 새 스냅샷을 합친다. 같은 hex 는 같은 칸을 유지한다 (UI 객체 풀의 칸 번호로 쓸 수 있음).
// 빠진 항공기는 missed 를 올리고 AC_FADE_POLLS 를 넘으면 칸을 비운다. 위치가 바뀌었으면 항적에 1점 추가.
// now_ms: 스냅샷을 받은 시각. 위치의 나이(snap->fetched_at - ts_utc)만큼 앞선 시각을 기준 시각으로 잡는다.
// 끝나면 ac_track_predict(t, now_ms) 를 한 번 부른 것과 같다.
void ac_track_merge(ac_table_t *t, const aircraft_snapshot_t *snap, uint32_t now_ms);

// 모든 칸의 현재 위치(x0, y0)를 now_ms 기준으로 외삽해 갱신한다 (1초마다).
void ac_track_predict(ac_table_t *t, uint32_t now_ms);

// a 의 위치에서 dt_s 초 동안 track·gspeed 로 직진했을 때의 위치. 지상, 방위 없음, 속도 0 이면 그대로.
// dt_s 는 0..AC_EXTRAP_MAX_S 로 자른다.
void ac_track_extrapolate(const aircraft_t *a, double dt_s, double *lat, double *lon);

// 항적 점을 오래된 것부터 out 에 복사하고 개수를 돌려준다 (out 은 AC_TRAIL_MAX 칸).
int ac_track_trail(const ac_entry_t *e, ac_point_t *out);

// hex 로 칸 번호 찾기 (없으면 -1)
int ac_track_find(const ac_table_t *t, const char *hex);

// 비상: 스쿽 7500(납치)/7600(무선 고장)/7700(비상) 또는 emergency 가 "none" 이 아님
bool ac_is_emergency(const aircraft_t *a);

#ifdef __cplusplus
}
#endif
