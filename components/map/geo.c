// Web Mercator 좌표 변환 (geo.h). 위경도 정밀도를 위해 double 로 계산한다 (호출 빈도가 낮음).

#include "geo.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DEG2RAD(d)      ((d) * M_PI / 180.0)
#define RAD2DEG(r)      ((r) * 180.0 / M_PI)
#define EARTH_RADIUS_M  6371008.8

static double clamp(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

double geo_world_size(int zoom)
{
    return ldexp((double)GEO_TILE_SIZE, zoom);
}

double geo_lon_to_x(double lon, int zoom)
{
    return (lon + 180.0) / 360.0 * geo_world_size(zoom);
}

double geo_lat_to_y(double lat, int zoom)
{
    double r = DEG2RAD(clamp(lat, -GEO_MAX_LAT, GEO_MAX_LAT));
    return (1.0 - log(tan(r) + 1.0 / cos(r)) / M_PI) / 2.0 * geo_world_size(zoom);
}

double geo_x_to_lon(double x, int zoom)
{
    return x / geo_world_size(zoom) * 360.0 - 180.0;
}

double geo_y_to_lat(double y, int zoom)
{
    double n = M_PI * (1.0 - 2.0 * y / geo_world_size(zoom));
    return RAD2DEG(atan(sinh(n)));
}

double geo_m_per_px(double lat, int zoom)
{
    return GEO_EARTH_M_PER_PX_Z0 * cos(DEG2RAD(clamp(lat, -GEO_MAX_LAT, GEO_MAX_LAT))) / ldexp(1.0, zoom);
}

geo_bounds_t geo_view_bounds(double center_lat, double center_lon, int zoom, int width_px, int height_px,
                             double margin)
{
    double world = geo_world_size(zoom);
    double cx = geo_lon_to_x(center_lon, zoom);
    double cy = geo_lat_to_y(center_lat, zoom);
    double hw = width_px / 2.0 * (1.0 + margin);
    double hh = height_px / 2.0 * (1.0 + margin);

    geo_bounds_t b;
    b.west = geo_x_to_lon(clamp(cx - hw, 0, world), zoom);
    b.east = geo_x_to_lon(clamp(cx + hw, 0, world), zoom);
    b.north = geo_y_to_lat(clamp(cy - hh, 0, world), zoom);
    b.south = geo_y_to_lat(clamp(cy + hh, 0, world), zoom);
    return b;
}

void geo_destination(double lat, double lon, double bearing_deg, double dist_m, double *out_lat, double *out_lon)
{
    double d = dist_m / EARTH_RADIUS_M;
    double b = DEG2RAD(bearing_deg);
    double p1 = DEG2RAD(lat);
    double l1 = DEG2RAD(lon);
    double p2 = asin(sin(p1) * cos(d) + cos(p1) * sin(d) * cos(b));
    double l2 = l1 + atan2(sin(b) * sin(d) * cos(p1), cos(d) - sin(p1) * sin(p2));
    *out_lat = RAD2DEG(p2);
    *out_lon = fmod(RAD2DEG(l2) + 540.0, 360.0) - 180.0;
}

double geo_distance_m(double lat1, double lon1, double lat2, double lon2)
{
    double dp = DEG2RAD(lat2 - lat1);
    double dl = DEG2RAD(lon2 - lon1);
    double a = sin(dp / 2) * sin(dp / 2) + cos(DEG2RAD(lat1)) * cos(DEG2RAD(lat2)) * sin(dl / 2) * sin(dl / 2);
    return 2.0 * EARTH_RADIUS_M * atan2(sqrt(a), sqrt(1.0 - a));
}

// "15L" → 번호 15, 접미사 'L'. 형식이 다르면 false
static bool runway_parse(const char *s, int *num, char *suffix)
{
    if (!s || s[0] < '0' || s[0] > '9') {
        return false;
    }
    char *end;
    long n = strtol(s, &end, 10);
    if (n < 1 || n > 36 || end - s > 2) {
        return false;
    }
    if (*end && (end[1] != '\0' || !strchr("LRC", *end))) {
        return false;
    }
    *num = (int)n;
    *suffix = *end;
    return true;
}

bool geo_runway_reciprocal(const char *a, const char *b)
{
    int na, nb;
    char sa, sb;
    if (!runway_parse(a, &na, &sa) || !runway_parse(b, &nb, &sb)) {
        return false;
    }
    int expect = (na + 18 - 1) % 36 + 1;   // 15 → 33, 18 → 36, 36 → 18
    char expect_s = sa == 'L' ? 'R' : sa == 'R' ? 'L' : sa;
    return nb == expect && sb == expect_s;
}
