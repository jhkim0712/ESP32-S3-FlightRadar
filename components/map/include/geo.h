// Web Mercator 좌표 변환 (순수 함수, ESP-IDF 에 의존하지 않음 → test/ 에서 단위 테스트).
// "월드 픽셀": 줌 z 에서 지구 전체가 256 * 2^z 픽셀 정사각형. 왼쪽 위 = (경도 -180, 위도 +85.0511).
// 스레드 안전성: 상태가 없으므로 어느 태스크에서나 호출할 수 있다.
#pragma once

#include <stdbool.h>
#include "app_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GEO_TILE_SIZE   256
#define GEO_MAX_LAT     85.0511287798       // Web Mercator 가 표현하는 최대 위도
#define GEO_EARTH_M_PER_PX_Z0  156543.03392 // 적도, 줌 0 에서 1픽셀의 길이 (m)

double geo_world_size(int zoom);                         // 256 * 2^zoom
double geo_lon_to_x(double lon, int zoom);               // 월드 픽셀 x
double geo_lat_to_y(double lat, int zoom);               // 월드 픽셀 y (위도는 ±GEO_MAX_LAT 로 자름)
double geo_x_to_lon(double x, int zoom);
double geo_y_to_lat(double y, int zoom);
double geo_m_per_px(double lat, int zoom);               // 축척 막대용

// 화면 중심(위경도)과 화면 크기(px)로 보이는 영역을 구한다. margin 0.1 = 가로세로 각각 10% 넓게.
// 경도는 -180..180, 위도는 ±GEO_MAX_LAT 로 자른다 (날짜변경선을 넘는 영역은 지원하지 않음).
geo_bounds_t geo_view_bounds(double center_lat, double center_lon, int zoom, int width_px, int height_px,
                             double margin);

// 시작점에서 방위 bearing_deg(진북 기준) 로 dist_m 만큼 간 지점 (구면 근사). 활주로 선 그리기용.
void geo_destination(double lat, double lon, double bearing_deg, double dist_m, double *out_lat, double *out_lon);

// 두 지점 사이 거리 (m, haversine)
double geo_distance_m(double lat1, double lon1, double lat2, double lon2);

// 활주로 끝 이름이 서로 반대편인지 ("15L" ↔ "33R", "16" ↔ "34", "09C" ↔ "27C")
bool geo_runway_reciprocal(const char *a, const char *b);

#ifdef __cplusplus
}
#endif
