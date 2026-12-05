// 공항 표 조회 (LittleFS /storage/airports.tsv, tools/make_airports.py 가 OurAirports 데이터로 만든다).
// 순수 C (stdio 만 사용) → test/ 에서 단위 테스트.
//
// 파일 형식: UTF-8, 한 줄에 공항 하나, 탭 구분. '#' 으로 시작하는 줄은 주석.
//   ICAO \t IATA \t lat \t lon \t elevation_ft \t country \t city \t name \t runways
//   runways = 활주로들을 ';' 로 구분, 활주로 하나는 ',' 로 구분한 9개 값:
//     le_ident,le_lat,le_lon,le_heading,he_ident,he_lat,he_lon,he_heading,length_ft
//   좌표나 방위를 모르면 빈 값. 예:
//   RKSI	ICN	37.469101	126.450996	23	KR	Incheon	Incheon International Airport	15L,37.48,126.43,152.6,33R,37.45,126.45,332.6,12303;...
// 스레드 안전성: 상태가 없다. 파일을 읽으므로 LVGL 태스크에서는 부르지 않는다 (net_worker 에서 사용).
#pragma once

#include <stdbool.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AIRPORT_DB_LINE_MAX     2048

typedef enum {
    AIRPORT_DB_OK = 0,
    AIRPORT_DB_NOT_FOUND,       // 표에 없는 코드
    AIRPORT_DB_NO_FILE,         // 파일을 열 수 없음
    AIRPORT_DB_BAD_CODE,        // 3–4자 영문/숫자가 아님
} airport_db_result_t;

// 한 줄 → airport_t. 첫 두 열(ICAO, IATA) 중 하나가 code 와 같을 때만 해석한다 (code 는 대문자).
// code 가 NULL 이면 무조건 해석. 형식이 틀리면 false.
bool airport_db_parse_line(const char *line, const char *code, airport_t *out);

// 파일에서 code(IATA 3자 또는 ICAO 4자, 대소문자 무관)를 찾는다.
airport_db_result_t airport_db_find(const char *path, const char *code, airport_t *out);

#ifdef __cplusplus
}
#endif
