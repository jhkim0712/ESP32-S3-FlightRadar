// airport_db.c(공항 표 한 줄 해석)와 map/geo.c(Web Mercator) 단위 테스트.

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "airport_db.h"
#include "geo.h"
#include "unity.h"

extern const char _binary_airports_sample_tsv_start[];

static airport_t s_ap;

// 내장된 표에서 code 를 찾는다 (airport_db_find 와 같은 방식, 파일 대신 메모리)
static bool find_in_sample(const char *code, airport_t *out)
{
    const char *p = _binary_airports_sample_tsv_start;
    char line[AIRPORT_DB_LINE_MAX];
    while (*p) {
        size_t len = strcspn(p, "\n");
        TEST_ASSERT_LESS_THAN(sizeof(line), len);
        memcpy(line, p, len);
        line[len] = '\0';
        if (airport_db_parse_line(line, code, out)) {
            return true;
        }
        p += len + (p[len] == '\n');
    }
    return false;
}

// ---- 공항 표 ----

TEST_CASE("airport: lookup by ICAO and IATA", "[airport]")
{
    TEST_ASSERT_TRUE(find_in_sample("RKSI", &s_ap));
    TEST_ASSERT_TRUE(s_ap.valid);
    TEST_ASSERT_EQUAL_STRING("RKSI", s_ap.icao);
    TEST_ASSERT_EQUAL_STRING("ICN", s_ap.iata);
    TEST_ASSERT_EQUAL_STRING("Incheon International Airport", s_ap.name);
    TEST_ASSERT_EQUAL_STRING("Seoul", s_ap.city);
    TEST_ASSERT_EQUAL_STRING("KR", s_ap.country_code);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 37.469101, s_ap.lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 126.450996, s_ap.lon);
    TEST_ASSERT_EQUAL_INT32(23, s_ap.elevation_ft);
    TEST_ASSERT_EQUAL_INT(8, s_ap.runway_count);   // 활주로 4개 x 양 끝
    TEST_ASSERT_EQUAL_STRING("15L", s_ap.runways[0].designator);
    TEST_ASSERT_EQUAL_STRING("33R", s_ap.runways[1].designator);
    TEST_ASSERT_EQUAL_INT16(145, s_ap.runways[0].heading_deg);
    TEST_ASSERT_EQUAL_INT16(325, s_ap.runways[1].heading_deg);
    TEST_ASSERT_EQUAL_INT32(12303, s_ap.runways[0].length_ft);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 37.4564, s_ap.runways[1].thr_lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 126.465, s_ap.runways[1].thr_lon);

    TEST_ASSERT_TRUE(find_in_sample("GMP", &s_ap));
    TEST_ASSERT_EQUAL_STRING("RKSS", s_ap.icao);
    TEST_ASSERT_TRUE(find_in_sample("LHR", &s_ap));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -0.459909, s_ap.lon);
    TEST_ASSERT_FALSE(find_in_sample("NOPE", &s_ap));
    TEST_ASSERT_FALSE(find_in_sample("RKS", &s_ap));   // 앞부분만 같은 코드
}

TEST_CASE("airport: missing columns and bad runways", "[airport]")
{
    TEST_ASSERT_TRUE(find_in_sample("XNOR", &s_ap));
    TEST_ASSERT_EQUAL_STRING("", s_ap.iata);
    TEST_ASSERT_EQUAL_STRING("", s_ap.city);
    TEST_ASSERT_EQUAL_INT32(0, s_ap.elevation_ft);
    TEST_ASSERT_EQUAL_INT(0, s_ap.runway_count);

    // 좌표 없는 끝(01), 위도 95(H2), 열이 모자란 활주로("bad,runway")는 빠진다
    TEST_ASSERT_TRUE(find_in_sample("XRW", &s_ap));
    TEST_ASSERT_EQUAL_INT(2, s_ap.runway_count);
    TEST_ASSERT_EQUAL_STRING("19", s_ap.runways[0].designator);
    TEST_ASSERT_EQUAL_INT16(-1, s_ap.runways[0].heading_deg);   // 방위 모름
    TEST_ASSERT_EQUAL_INT32(5000, s_ap.runways[0].length_ft);
    TEST_ASSERT_EQUAL_STRING("H1", s_ap.runways[1].designator);
    TEST_ASSERT_EQUAL_INT16(0, s_ap.runways[1].heading_deg);

    TEST_ASSERT_FALSE(find_in_sample("XBAD", &s_ap));   // 위도가 숫자가 아님
    TEST_ASSERT_FALSE(airport_db_parse_line("# comment", NULL, &s_ap));
    TEST_ASSERT_FALSE(airport_db_parse_line("", NULL, &s_ap));
    TEST_ASSERT_FALSE(airport_db_parse_line("ABCD\tABC\t1.0", NULL, &s_ap));
    TEST_ASSERT_FALSE(airport_db_parse_line(NULL, NULL, &s_ap));
}

TEST_CASE("airport: find rejects bad codes and missing file", "[airport]")
{
    TEST_ASSERT_EQUAL_INT(AIRPORT_DB_BAD_CODE, airport_db_find("/nope.tsv", "AB", &s_ap));
    TEST_ASSERT_EQUAL_INT(AIRPORT_DB_BAD_CODE, airport_db_find("/nope.tsv", "ABCDE", &s_ap));
    TEST_ASSERT_EQUAL_INT(AIRPORT_DB_BAD_CODE, airport_db_find("/nope.tsv", "A-B", &s_ap));
    TEST_ASSERT_EQUAL_INT(AIRPORT_DB_BAD_CODE, airport_db_find("/nope.tsv", NULL, &s_ap));
    TEST_ASSERT_EQUAL_INT(AIRPORT_DB_NO_FILE, airport_db_find("/nope.tsv", "RKSI", &s_ap));
}

// ---- Web Mercator ----

TEST_CASE("geo: projection and inverse", "[geo]")
{
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 128.0, geo_lon_to_x(0, 0));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 128.0, geo_lat_to_y(0, 0));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, geo_lon_to_x(-180, 3));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 2048.0, geo_lon_to_x(180, 3));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, geo_lat_to_y(GEO_MAX_LAT, 5));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, geo_lat_to_y(89.9, 5));    // 잘림

    // 인천공항, 줌 9 → 타일 (435, 198)
    double x = geo_lon_to_x(126.450996, 9), y = geo_lat_to_y(37.469101, 9);
    TEST_ASSERT_DOUBLE_WITHIN(1e-3, 111575.4026, x);
    TEST_ASSERT_DOUBLE_WITHIN(1e-3, 50802.6411, y);
    TEST_ASSERT_EQUAL_INT(435, (int)floor(x / GEO_TILE_SIZE));
    TEST_ASSERT_EQUAL_INT(198, (int)floor(y / GEO_TILE_SIZE));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 126.450996, geo_x_to_lon(x, 9));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 37.469101, geo_y_to_lat(y, 9));
    for (int z = 6; z <= 12; z++) {
        TEST_ASSERT_DOUBLE_WITHIN(1e-9, -33.9, geo_y_to_lat(geo_lat_to_y(-33.9, z), z));
    }

    TEST_ASSERT_DOUBLE_WITHIN(1e-6, GEO_EARTH_M_PER_PX_Z0, geo_m_per_px(0, 0));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, GEO_EARTH_M_PER_PX_Z0 / 512 * cos(37.469101 * M_PI / 180),
                              geo_m_per_px(37.469101, 9));
}

TEST_CASE("geo: view bounds", "[geo]")
{
    const double lat = 37.469101, lon = 126.450996;
    geo_bounds_t b = geo_view_bounds(lat, lon, 9, 800, 432, 0.1);
    TEST_ASSERT_TRUE(b.north > lat && lat > b.south);
    TEST_ASSERT_TRUE(b.west < lon && lon < b.east);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 880.0 / (256.0 * 512.0) * 360.0, b.east - b.west);   // 880px
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, lon, (b.east + b.west) / 2);
    TEST_ASSERT_TRUE(b.north - lat < lat - b.south);                 // 메르카토르: 위쪽이 좁다
    TEST_ASSERT_DOUBLE_WITHIN(0.005, 1.036, b.north - b.south);      // 475.2px * (360/2^17) * cos(37.47)

    b = geo_view_bounds(89.0, 179.9, 6, 800, 432, 0.1);   // 가장자리에서 범위를 넘지 않는다
    TEST_ASSERT_TRUE(b.north <= GEO_MAX_LAT + 1e-9 && b.east <= 180.0 && b.north > b.south);
}

TEST_CASE("geo: distance, destination, runway pairs", "[geo]")
{
    TEST_ASSERT_DOUBLE_WITHIN(0.5, 111195.08, geo_distance_m(0, 0, 0, 1));
    TEST_ASSERT_DOUBLE_WITHIN(1.0, 865.06, geo_distance_m(37.46, 126.45, 37.4601, 126.4402));
    double la, lo;
    geo_destination(0, 0, 90, 111195.08, &la, &lo);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, la);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 1.0, lo);
    geo_destination(37.4839, 126.44, 145, 3750, &la, &lo);   // 15L 끝에서 3.75 km
    TEST_ASSERT_DOUBLE_WITHIN(1.0, 3750.0, geo_distance_m(37.4839, 126.44, la, lo));
    geo_destination(0, 179.99, 90, 10000, &la, &lo);          // 날짜변경선을 넘으면 -180 쪽으로
    TEST_ASSERT_TRUE(lo < -179.9);

    TEST_ASSERT_TRUE(geo_runway_reciprocal("15L", "33R"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("33R", "15L"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("16", "34"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("09C", "27C"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("18", "36"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("36", "18"));
    TEST_ASSERT_TRUE(geo_runway_reciprocal("05", "23"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal("15L", "33L"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal("15", "32"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal("H1", "H2"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal("15X", "33X"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal("", "33"));
    TEST_ASSERT_FALSE(geo_runway_reciprocal(NULL, "33"));
}
