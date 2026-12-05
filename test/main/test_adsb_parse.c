// adsb_parse.c 단위 테스트: test/fixtures 의 readsb(ADSBexchange v2) 형식 응답을 해석해 본다.

#include <string.h>
#include "adsb_parse.h"
#include "unity.h"

extern const char _binary_adsb_point_json_start[];
extern const char _binary_adsb_empty_json_start[];
extern const char _binary_adsb_bad_ac_json_start[];
extern const char _binary_adsb_error_json_start[];

#define NOW_S   1796492406   // fixture 의 "now" (ms) / 1000

static aircraft_t s_items[APP_MAX_AIRCRAFT];   // 큰 배열은 스택에 두지 않는다

static const adsb_filter_t k_filter = {
    .center_lat = 37.46, .center_lon = 126.45, .bounds = NULL, .skip_ground_vehicles = true,
};

TEST_CASE("adsb: fields, filtering, nearest first", "[adsb]")
{
    int in_range = -1;
    time_t now = 0;
    int n = adsb_parse_aircraft(_binary_adsb_point_json_start, &k_filter, s_items, APP_MAX_AIRCRAFT, &in_range, &now);
    // 지상국(TWR), C1 차량, 좌표·주소 없음/잘못됨, 객체 아님 → 제외
    TEST_ASSERT_EQUAL_INT(5, n);
    TEST_ASSERT_EQUAL_INT(5, in_range);
    TEST_ASSERT_EQUAL_INT64(NOW_S, now);

    // 가까운 순: 71be12 (0.9 km), 2a0b11 (15 km), 789271 (22 km), 71c0aa (63 km), 71c0ae (65 km)
    const aircraft_t *a = &s_items[0];
    TEST_ASSERT_EQUAL_STRING("71be12", a->hex);
    TEST_ASSERT_EQUAL_STRING("KAL017", a->callsign);   // 뒤 공백 제거
    TEST_ASSERT_EQUAL_STRING("KAL", a->operator_icao);
    TEST_ASSERT_EQUAL_STRING("HL7782", a->reg);
    TEST_ASSERT_EQUAL_STRING("B77W", a->type);
    TEST_ASSERT_TRUE(a->on_ground);
    TEST_ASSERT_EQUAL_INT32(0, a->alt_ft);
    TEST_ASSERT_TRUE(a->has_track);
    TEST_ASSERT_EQUAL_INT16(152, a->track_deg);          // track 없음 → true_heading
    TEST_ASSERT_EQUAL_INT16(12, a->gspeed_kt);
    TEST_ASSERT_EQUAL_INT64(NOW_S - 2, a->ts_utc);       // seen_pos 2.4

    a = &s_items[1];
    TEST_ASSERT_EQUAL_STRING("2a0b11", a->hex);          // "~" 제거
    TEST_ASSERT_EQUAL_STRING("tisb_other", a->source);
    TEST_ASSERT_EQUAL_STRING("", a->callsign);
    TEST_ASSERT_EQUAL_INT16(350, a->track_deg);          // -10 → 350
    TEST_ASSERT_EQUAL_INT32(3500, a->alt_ft);

    a = &s_items[2];
    TEST_ASSERT_EQUAL_STRING("789271", a->hex);
    TEST_ASSERT_EQUAL_STRING("HKE615", a->callsign);
    TEST_ASSERT_EQUAL_STRING("HKE", a->operator_icao);
    TEST_ASSERT_EQUAL_STRING("B-KKA", a->reg);
    TEST_ASSERT_EQUAL_STRING("A21N", a->type);
    TEST_ASSERT_EQUAL_STRING("A3", a->category);
    TEST_ASSERT_EQUAL_STRING("7133", a->squawk);
    TEST_ASSERT_EQUAL_STRING("none", a->emergency);
    TEST_ASSERT_EQUAL_STRING("adsb_icao", a->source);
    TEST_ASSERT_FALSE(a->on_ground);
    TEST_ASSERT_EQUAL_INT32(16750, a->alt_ft);           // alt_baro 우선
    TEST_ASSERT_EQUAL_INT16(387, a->gspeed_kt);
    TEST_ASSERT_EQUAL_INT16(156, a->track_deg);
    TEST_ASSERT_EQUAL_INT16(2624, a->vspeed_fpm);        // baro_rate 우선
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 37.290949, a->lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 126.315308, a->lon);
    TEST_ASSERT_EQUAL_INT64(NOW_S, a->ts_utc);

    a = &s_items[3];
    TEST_ASSERT_EQUAL_STRING("71c0aa", a->hex);
    TEST_ASSERT_EQUAL_STRING("mlat", a->source);
    TEST_ASSERT_EQUAL_INT32(24000, a->alt_ft);           // alt_baro 없음 → alt_geom
    TEST_ASSERT_EQUAL_INT16(0, a->track_deg);            // 359.6 → 360 → 0
    TEST_ASSERT_EQUAL_INT16(-1088, a->vspeed_fpm);       // geom_rate
    TEST_ASSERT_EQUAL_STRING("7700", a->squawk);
    TEST_ASSERT_EQUAL_STRING("general", a->emergency);

    a = &s_items[4];
    TEST_ASSERT_EQUAL_STRING("71c0ae", a->hex);
    TEST_ASSERT_EQUAL_STRING("N12345VE", a->callsign);   // char[9] 로 잘림
    TEST_ASSERT_EQUAL_STRING("", a->operator_icao);      // "N12" 는 항공사 코드가 아님
    TEST_ASSERT_EQUAL_INT32(100000, a->alt_ft);          // 상한
    TEST_ASSERT_EQUAL_INT16(0, a->gspeed_kt);            // 하한
    TEST_ASSERT_EQUAL_INT16(-32000, a->vspeed_fpm);
    TEST_ASSERT_FALSE(a->has_track);
    TEST_ASSERT_EQUAL_INT64(0, a->ts_utc);               // seen_pos 이상값
}

TEST_CASE("adsb: max keeps the nearest", "[adsb]")
{
    int in_range = 0;
    int n = adsb_parse_aircraft(_binary_adsb_point_json_start, &k_filter, s_items, 3, &in_range, NULL);
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_INT(5, in_range);
    TEST_ASSERT_EQUAL_STRING("71be12", s_items[0].hex);
    TEST_ASSERT_EQUAL_STRING("2a0b11", s_items[1].hex);
    TEST_ASSERT_EQUAL_STRING("789271", s_items[2].hex);
    TEST_ASSERT_EQUAL_INT(0, adsb_parse_aircraft(_binary_adsb_point_json_start, &k_filter, s_items, 0, &in_range,
                                                 NULL));
    TEST_ASSERT_EQUAL_INT(5, in_range);
}

TEST_CASE("adsb: bounds filter and no ground-vehicle filter", "[adsb]")
{
    const geo_bounds_t b = { .north = 37.5, .south = 37.2, .west = 126.2, .east = 126.5 };
    adsb_filter_t f = k_filter;
    f.bounds = &b;
    int in_range = 0;
    TEST_ASSERT_EQUAL_INT(2, adsb_parse_aircraft(_binary_adsb_point_json_start, &f, s_items, APP_MAX_AIRCRAFT,
                                                 &in_range, NULL));
    TEST_ASSERT_EQUAL_STRING("71be12", s_items[0].hex);
    TEST_ASSERT_EQUAL_STRING("789271", s_items[1].hex);

    f = k_filter;
    f.skip_ground_vehicles = false;
    TEST_ASSERT_EQUAL_INT(7, adsb_parse_aircraft(_binary_adsb_point_json_start, &f, s_items, APP_MAX_AIRCRAFT,
                                                 &in_range, NULL));
    TEST_ASSERT_EQUAL_INT(7, adsb_parse_aircraft(_binary_adsb_point_json_start, NULL, s_items, APP_MAX_AIRCRAFT,
                                                 &in_range, NULL));
}

TEST_CASE("adsb: empty and invalid responses", "[adsb]")
{
    int in_range = -1;
    time_t now = 0;
    TEST_ASSERT_EQUAL_INT(0, adsb_parse_aircraft(_binary_adsb_empty_json_start, &k_filter, s_items, APP_MAX_AIRCRAFT,
                                                 &in_range, &now));
    TEST_ASSERT_EQUAL_INT(0, in_range);
    TEST_ASSERT_EQUAL_INT64(NOW_S, now);
    TEST_ASSERT_EQUAL_INT(0, adsb_parse_aircraft("{}", &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, adsb_parse_aircraft("{\"ac\": null}", &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, adsb_parse_aircraft(_binary_adsb_bad_ac_json_start, &k_filter, s_items,
                                                  APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, adsb_parse_aircraft("", &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, adsb_parse_aircraft("[]", &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, adsb_parse_aircraft("{\"ac\": [", &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, adsb_parse_aircraft(NULL, &k_filter, s_items, APP_MAX_AIRCRAFT, NULL, NULL));
}

TEST_CASE("adsb: error body", "[adsb]")
{
    char buf[96];
    adsb_parse_error(_binary_adsb_error_json_start, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("Please visit https://airplanes.live/api-plans", buf);
    adsb_parse_error("{\"msg\": \"No error\"}", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("No error", buf);
    char small[8];
    adsb_parse_error(_binary_adsb_error_json_start, small, sizeof(small));
    TEST_ASSERT_EQUAL_STRING("Please ", small);
    adsb_parse_error("<html>502 Bad Gateway</html>", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("", buf);
    adsb_parse_error(NULL, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("", buf);
}

TEST_CASE("adsb: query radius covers the view", "[adsb]")
{
    const geo_bounds_t b = { .north = 37.5, .south = 37.4, .west = 126.4, .east = 126.6 };
    // 중심 (37.45, 126.5) → 모서리까지 약 10.1 km = 5.4 NM → 6
    TEST_ASSERT_EQUAL_INT(6, adsb_radius_nm(37.45, 126.5, &b));
}
