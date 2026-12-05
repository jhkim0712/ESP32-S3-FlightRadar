// ADS-B 집계 서비스 응답 파서 (readsb / ADSBexchange v2 JSON). ESP-IDF 에 의존하지 않는다 → test/ 에서 단위 테스트.
//
// 응답 예: {"ac":[{"hex":"789271","type":"adsb_icao","flight":"HKE615  ","r":"B-KKA","t":"A21N",
//            "alt_baro":16750,"gs":387.4,"track":156.41,"baro_rate":2624,"squawk":"7133","emergency":"none",
//            "category":"A3","lat":37.29,"lon":126.31,"seen_pos":0.0, ...}, ...],
//           "msg":"No error","now":1796492406001,"total":7}
// 선택 필드는 빠지거나 null 일 수 있고, "alt_baro" 는 숫자 또는 "ground" 다. 문자열은 고정 길이로 잘라 복사한다.
// 스레드 안전성: 상태가 없다 (어느 태스크에서나).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double              center_lat, center_lon;   // 거리 정렬 기준 (요청 중심)
    const geo_bounds_t *bounds;                   // NULL 이 아니면 이 영역 밖 항공기는 버린다
    bool                skip_ground_vehicles;     // category C* (차량·장애물), 기종 "TWR"/"GND" (지상국) 제외
} adsb_filter_t;

// "ac" 배열을 해석해 가까운 순으로 최대 max 대를 items 에 넣는다.
// 반환: 넣은 수 (0..max), JSON 이 잘못되면 -1.
// in_range: 필터를 통과한 항공기 수 (max 로 자르기 전). now_utc: 응답의 "now" (없으면 0).
int adsb_parse_aircraft(const char *json, const adsb_filter_t *filter, aircraft_t *items, int max,
                        int *in_range, time_t *now_utc);

// 오류 응답 본문 → 한 줄 ({"error": "..."} 또는 {"msg": "..."}). 해석할 수 없으면 "".
void adsb_parse_error(const char *json, char *out, size_t size);

// 중심에서 화면 영역(bounds)의 가장 먼 모서리까지 거리 (해리, 올림). 요청 반경 계산용.
int adsb_radius_nm(double center_lat, double center_lon, const geo_bounds_t *b);

#ifdef __cplusplus
}
#endif
