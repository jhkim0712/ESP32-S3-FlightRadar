// 설정 관련 순수 함수 (NVS 에 의존하지 않음 → test/ 에서 단위 테스트): 최근 공항 목록, 화면 꺼짐 예약 시간 판정.

#include <string.h>
#include "app_storage.h"

bool recent_airports_push(recent_airports_t *r, const char *code)
{
    if (!code || !code[0] || strlen(code) >= sizeof(r->code[0])) {
        return false;
    }
    if (strcmp(r->code[0], code) == 0) {
        return false;   // 이미 맨 앞
    }
    // 같은 코드가 뒤에 있으면 그 자리까지만, 없으면 마지막 칸까지 한 칸씩 밀어낸다
    int last = SETTINGS_RECENT_AIRPORTS - 1;
    for (int i = 1; i < SETTINGS_RECENT_AIRPORTS; i++) {
        if (strcmp(r->code[i], code) == 0) {
            last = i;
            break;
        }
    }
    for (int i = last; i > 0; i--) {
        memcpy(r->code[i], r->code[i - 1], sizeof(r->code[i]));
    }
    strlcpy(r->code[0], code, sizeof(r->code[0]));
    return true;
}

bool settings_screen_off_at(bool enabled, int start_min, int end_min, int now_min)
{
    if (!enabled || start_min == end_min) {
        return false;   // 시작 = 끝: 꺼지는 시간 없음
    }
    if (start_min < end_min) {
        return now_min >= start_min && now_min < end_min;
    }
    return now_min >= start_min || now_min < end_min;   // 자정을 넘김 (예: 23:00–07:00)
}
