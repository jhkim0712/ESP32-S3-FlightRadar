// fr24_parse.c 단위 테스트: test/fixtures 의 API 응답 예시(공식 사양 예시 + 직접 만든 예외 사례)를 해석해 본다.

#include <math.h>
#include <string.h>
#include "fr24_parse.h"
#include "unity.h"

#define FIXTURE(name)                                                  \
    extern const char _binary_##name##_json_start[];                   \
    static const char *const fx_##name = _binary_##name##_json_start

FIXTURE(airport_essa_full);
FIXTURE(airport_edge);
FIXTURE(airport_no_coords);
FIXTURE(positions_full);
FIXTURE(positions_edge);
FIXTURE(positions_empty);
FIXTURE(positions_bad_data);
FIXTURE(usage_24h);
FIXTURE(error_401);
FIXTURE(error_402);
FIXTURE(error_404);
FIXTURE(error_429);

static aircraft_t s_items[APP_MAX_AIRCRAFT];   // 큰 배열은 스택에 두지 않는다
static airport_t  s_airport;

// 문자열이 UTF-8 로 올바르게 끝나는지 (문자 중간에서 잘리지 않았는지)
static bool utf8_complete(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int extra = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0) {
            return false;
        }
        p++;
        for (int i = 0; i < extra; i++, p++) {
            if ((*p & 0xC0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

// ---- ISO 8601 ----

TEST_CASE("iso8601: UTC, fraction, offset", "[fr24]")
{
    time_t t = -1;
    TEST_ASSERT_TRUE(fr24_parse_iso8601("1970-01-01T00:00:00Z", &t));
    TEST_ASSERT_EQUAL_INT64(0, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2023-11-08T10:10:00Z", &t));
    TEST_ASSERT_EQUAL_INT64(1699438200, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2023-11-08T10:10:00.987Z", &t));
    TEST_ASSERT_EQUAL_INT64(1699438200, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2026-03-01T00:00:00+09:00", &t));
    TEST_ASSERT_EQUAL_INT64(1772290800, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2024-01-01T00:00:00+0530", &t));
    TEST_ASSERT_EQUAL_INT64(1704067200 - 19800, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2024-01-01T00:00:00-01:00", &t));
    TEST_ASSERT_EQUAL_INT64(1704067200 + 3600, t);
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2024-02-29T12:00:00Z", &t));   // 윤년
    TEST_ASSERT_TRUE(fr24_parse_iso8601("2024-01-01 00:00:00", &t));    // 오프셋 없음 → UTC
    TEST_ASSERT_EQUAL_INT64(1704067200, t);
}

TEST_CASE("iso8601: rejects bad input", "[fr24]")
{
    time_t t = 123;
    TEST_ASSERT_FALSE(fr24_parse_iso8601(NULL, &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("not a date", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2024-01-01", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2023-02-29T00:00:00Z", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2024-13-01T00:00:00Z", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2024-01-01T24:00:00Z", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2024-01-01T00:00:00Zjunk", &t));
    TEST_ASSERT_FALSE(fr24_parse_iso8601("2024-01-01T00:00:00.Z", &t));
    TEST_ASSERT_EQUAL_INT64(123, t);   // 실패하면 건드리지 않는다
}

// ---- bounds ----

TEST_CASE("bounds: format north,south,west,east", "[fr24]")
{
    char buf[64];
    geo_bounds_t b = { .north = 37.5, .south = 37.4, .west = 126.4, .east = 126.5 };
    TEST_ASSERT_TRUE(fr24_format_bounds(&b, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("37.500,37.400,126.400,126.500", buf);

    b = (geo_bounds_t){ .north = 10.0, .south = -10.25, .west = -170.5, .east = -169.9996 };
    TEST_ASSERT_TRUE(fr24_format_bounds(&b, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("10.000,-10.250,-170.500,-170.000", buf);

    b = (geo_bounds_t){ .north = 0.0004, .south = -0.0006, .west = -0.0004, .east = 0.0 };
    TEST_ASSERT_TRUE(fr24_format_bounds(&b, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("0.000,-0.001,0.000,0.000", buf);
}

TEST_CASE("bounds: rejects invalid", "[fr24]")
{
    char buf[64];
    geo_bounds_t b = { .north = 37.4, .south = 37.5, .west = 126.4, .east = 126.5 };
    TEST_ASSERT_FALSE(fr24_format_bounds(&b, buf, sizeof(buf)));            // north < south
    b = (geo_bounds_t){ .north = 37.4001, .south = 37.4, .west = 1, .east = 2 };
    TEST_ASSERT_FALSE(fr24_format_bounds(&b, buf, sizeof(buf)));            // 반올림하면 같아짐
    b = (geo_bounds_t){ .north = 91, .south = 37.4, .west = 1, .east = 2 };
    TEST_ASSERT_FALSE(fr24_format_bounds(&b, buf, sizeof(buf)));
    b = (geo_bounds_t){ .north = 38, .south = 37, .west = -181, .east = 2 };
    TEST_ASSERT_FALSE(fr24_format_bounds(&b, buf, sizeof(buf)));
    b = (geo_bounds_t){ .north = 37.5, .south = 37.4, .west = 126.4, .east = 126.5 };
    TEST_ASSERT_FALSE(fr24_format_bounds(&b, buf, 20));                     // 버퍼 부족
    TEST_ASSERT_FALSE(fr24_format_bounds(NULL, buf, sizeof(buf)));
}

TEST_CASE("bounds: around airport at zoom 9", "[fr24]")
{
    const double lat = 37.469075, lon = 126.450517;
    geo_bounds_t b = fr24_bounds_around(lat, lon, 9, 800, 432, 0.1);
    TEST_ASSERT_TRUE(b.north > lat && lat > b.south);
    TEST_ASSERT_TRUE(b.west < lon && lon < b.east);
    // 가로: 880px / (256 * 2^9 px) * 360도
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 880.0 / (256.0 * 512.0) * 360.0, b.east - b.west);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, lon, (b.east + b.west) / 2);
    // 세로는 메르카토르라 위쪽이 조금 좁다
    TEST_ASSERT_TRUE(b.north - lat < lat - b.south);
    // 475.2px * (360 / 2^17) * cos(37.47도) = 약 1.036도
    TEST_ASSERT_DOUBLE_WITHIN(0.005, 1.036, b.north - b.south);

    // 경계 근처에서 범위를 넘지 않는다
    b = fr24_bounds_around(89.0, 179.9, 6, 800, 432, 0.1);
    TEST_ASSERT_TRUE(b.north <= 85.06 && b.east <= 180.0 && b.north > b.south);
}

// ---- 공항 ----

TEST_CASE("airport: spec example (ESSA)", "[fr24]")
{
    TEST_ASSERT_TRUE(fr24_parse_airport(fx_airport_essa_full, &s_airport));
    TEST_ASSERT_TRUE(s_airport.valid);
    TEST_ASSERT_EQUAL_STRING("ARN", s_airport.iata);
    TEST_ASSERT_EQUAL_STRING("ESSA", s_airport.icao);
    TEST_ASSERT_EQUAL_STRING("Stockholm Arlanda Airport", s_airport.name);
    TEST_ASSERT_EQUAL_STRING("Stockholm", s_airport.city);
    TEST_ASSERT_EQUAL_STRING("SE", s_airport.country_code);
    TEST_ASSERT_EQUAL_STRING("SWEDEN", s_airport.country_name);
    TEST_ASSERT_EQUAL_STRING("Europe/Stockholm", s_airport.tz_name);
    TEST_ASSERT_EQUAL_INT32(7200, s_airport.tz_offset_s);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 59.653545, s_airport.lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 17.939816, s_airport.lon);
    TEST_ASSERT_EQUAL_INT32(137, s_airport.elevation_ft);
    TEST_ASSERT_EQUAL_INT(1, s_airport.runway_count);
    TEST_ASSERT_EQUAL_STRING("01L", s_airport.runways[0].designator);
    TEST_ASSERT_EQUAL_INT16(4, s_airport.runways[0].heading_deg);
    TEST_ASSERT_EQUAL_INT32(10830, s_airport.runways[0].length_ft);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 59.637252777777775, s_airport.runways[0].thr_lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 17.91322222222222, s_airport.runways[0].thr_lon);
}

TEST_CASE("airport: nulls, long name, bad runways", "[fr24]")
{
    TEST_ASSERT_TRUE(fr24_parse_airport(fx_airport_edge, &s_airport));
    TEST_ASSERT_EQUAL_STRING("RKSI", s_airport.icao);
    TEST_ASSERT_TRUE(strlen(s_airport.name) < sizeof(s_airport.name));
    TEST_ASSERT_TRUE(strncmp(s_airport.name, "인천", strlen("인천")) == 0);
    TEST_ASSERT_TRUE(utf8_complete(s_airport.name));
    TEST_ASSERT_EQUAL_STRING("", s_airport.country_code);   // country: null
    TEST_ASSERT_EQUAL_INT32(0, s_airport.elevation_ft);     // elevation: null
    TEST_ASSERT_EQUAL_INT32(32400, s_airport.tz_offset_s);
    // 좌표 없는 33R, 범위 밖 BAD 는 빠진다
    TEST_ASSERT_EQUAL_INT(2, s_airport.runway_count);
    TEST_ASSERT_EQUAL_STRING("15L", s_airport.runways[0].designator);
    TEST_ASSERT_EQUAL_INT16(15, s_airport.runways[0].heading_deg);    // 375 → 15
    TEST_ASSERT_EQUAL_STRING("16", s_airport.runways[1].designator);
    TEST_ASSERT_EQUAL_INT16(336, s_airport.runways[1].heading_deg);   // -24 → 336
    TEST_ASSERT_EQUAL_INT32(0, s_airport.runways[1].length_ft);
}

TEST_CASE("airport: rejects missing coordinates and bad JSON", "[fr24]")
{
    TEST_ASSERT_FALSE(fr24_parse_airport(fx_airport_no_coords, &s_airport));
    TEST_ASSERT_FALSE(s_airport.valid);
    TEST_ASSERT_FALSE(fr24_parse_airport("", &s_airport));
    TEST_ASSERT_FALSE(fr24_parse_airport("[1,2]", &s_airport));
    TEST_ASSERT_FALSE(fr24_parse_airport("{\"lat\": 1", &s_airport));
    TEST_ASSERT_FALSE(fr24_parse_airport(NULL, &s_airport));
    TEST_ASSERT_FALSE(fr24_parse_airport(fx_error_404, &s_airport));
}

// ---- 항공기 ----

TEST_CASE("positions: spec example (AF1463)", "[fr24]")
{
    int seen = -1;
    TEST_ASSERT_EQUAL_INT(1, fr24_parse_positions(fx_positions_full, s_items, APP_MAX_AIRCRAFT, &seen));
    TEST_ASSERT_EQUAL_INT(1, seen);
    const aircraft_t *a = &s_items[0];
    TEST_ASSERT_EQUAL_STRING("321a0cc3", a->fr24_id);
    TEST_ASSERT_EQUAL_STRING("AF1463", a->flight);
    TEST_ASSERT_EQUAL_STRING("AFR1463", a->callsign);
    TEST_ASSERT_EQUAL_STRING("394C19", a->hex);
    TEST_ASSERT_EQUAL_STRING("A321", a->type);
    TEST_ASSERT_EQUAL_STRING("F-GTAZ", a->reg);
    TEST_ASSERT_EQUAL_STRING("THY", a->operating_as);
    TEST_ASSERT_EQUAL_STRING("THY", a->painted_as);
    TEST_ASSERT_EQUAL_STRING("ARN", a->orig_iata);
    TEST_ASSERT_EQUAL_STRING("ESSA", a->orig_icao);
    TEST_ASSERT_EQUAL_STRING("LHR", a->dest_iata);
    TEST_ASSERT_EQUAL_STRING("EGLL", a->dest_icao);
    TEST_ASSERT_EQUAL_STRING("6135", a->squawk);
    TEST_ASSERT_EQUAL_STRING("ADSB", a->source);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -0.08806, a->lat);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -168.07118, a->lon);
    TEST_ASSERT_EQUAL_INT32(38000, a->alt_ft);
    TEST_ASSERT_EQUAL_INT16(500, a->gspeed_kt);
    TEST_ASSERT_EQUAL_INT16(340, a->vspeed_fpm);
    TEST_ASSERT_EQUAL_INT16(219, a->track_deg);
    TEST_ASSERT_EQUAL_INT64(1699438200, a->ts_utc);
    TEST_ASSERT_EQUAL_INT64(1699459944, a->eta_utc);
}

TEST_CASE("positions: missing fields, clamping, skipped entries", "[fr24]")
{
    int seen = -1;
    int n = fr24_parse_positions(fx_positions_edge, s_items, APP_MAX_AIRCRAFT, &seen);
    TEST_ASSERT_EQUAL_INT(7, seen);
    TEST_ASSERT_EQUAL_INT(3, n);   // lat 없음, fr24_id 없음, lat 91, 객체 아님 → 제외

    const aircraft_t *a = &s_items[0];
    TEST_ASSERT_EQUAL_STRING("aaaa0001", a->fr24_id);
    TEST_ASSERT_EQUAL_STRING("", a->flight);                  // null
    TEST_ASSERT_EQUAL_STRING("KAL123VER", a->callsign);       // 잘림 (char[10])
    TEST_ASSERT_EQUAL_STRING("7700", a->squawk);              // 숫자 → 4자리
    TEST_ASSERT_EQUAL_INT16(0, a->track_deg);                 // 360 → 0
    TEST_ASSERT_EQUAL_INT64(1772290800, a->ts_utc);           // +09:00, 소수 초
    TEST_ASSERT_EQUAL_INT64(0, a->eta_utc);

    a = &s_items[1];
    TEST_ASSERT_EQUAL_STRING("aaaa0002", a->fr24_id);
    TEST_ASSERT_EQUAL_INT16(270, a->track_deg);               // -90 → 270
    TEST_ASSERT_EQUAL_INT32(100000, a->alt_ft);               // 상한
    TEST_ASSERT_EQUAL_INT16(-32000, a->vspeed_fpm);           // 하한
    TEST_ASSERT_EQUAL_INT64(0, a->ts_utc);                    // 잘못된 날짜
    TEST_ASSERT_EQUAL_STRING("", a->squawk);

    a = &s_items[2];
    TEST_ASSERT_EQUAL_STRING("aaaa0005", a->fr24_id);
    TEST_ASSERT_EQUAL_STRING("7500", a->squawk);
    TEST_ASSERT_EQUAL_STRING("B77W", a->type);
    TEST_ASSERT_EQUAL_STRING("HL7782", a->reg);
}

TEST_CASE("positions: max limits output", "[fr24]")
{
    int seen = 0;
    TEST_ASSERT_EQUAL_INT(1, fr24_parse_positions(fx_positions_edge, s_items, 1, &seen));
    TEST_ASSERT_EQUAL_INT(7, seen);
    TEST_ASSERT_EQUAL_STRING("aaaa0001", s_items[0].fr24_id);
    TEST_ASSERT_EQUAL_INT(0, fr24_parse_positions(fx_positions_full, s_items, 0, NULL));
}

TEST_CASE("positions: empty and invalid responses", "[fr24]")
{
    int seen = -1;
    TEST_ASSERT_EQUAL_INT(0, fr24_parse_positions(fx_positions_empty, s_items, APP_MAX_AIRCRAFT, &seen));
    TEST_ASSERT_EQUAL_INT(0, seen);
    TEST_ASSERT_EQUAL_INT(0, fr24_parse_positions("{}", s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(0, fr24_parse_positions("{\"data\": null}", s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, fr24_parse_positions(fx_positions_bad_data, s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, fr24_parse_positions("", s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, fr24_parse_positions("[]", s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, fr24_parse_positions("{\"data\": [", s_items, APP_MAX_AIRCRAFT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, fr24_parse_positions(NULL, s_items, APP_MAX_AIRCRAFT, NULL));
}

// ---- 사용량 / 오류 ----

TEST_CASE("usage: sums credits and requests", "[fr24]")
{
    long credits = -1, requests = -1;
    TEST_ASSERT_TRUE(fr24_parse_usage(fx_usage_24h, &credits, &requests));
    TEST_ASSERT_EQUAL_INT32(1036, credits);
    TEST_ASSERT_EQUAL_INT32(6, requests);
    TEST_ASSERT_TRUE(fr24_parse_usage("{\"data\": []}", &credits, &requests));
    TEST_ASSERT_EQUAL_INT32(0, credits);
    TEST_ASSERT_FALSE(fr24_parse_usage("oops", &credits, &requests));
}

TEST_CASE("error: message and details", "[fr24]")
{
    char buf[160];
    fr24_parse_error(fx_error_402, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("Forbidden: Credit limit reached. Please top up your account.", buf);
    fr24_parse_error(fx_error_404, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("Not found", buf);
    fr24_parse_error(fx_error_429, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("Rate limit exceeded: You have made too many requests", buf);
    char small[20];
    fr24_parse_error(fx_error_401, small, sizeof(small));
    TEST_ASSERT_EQUAL_STRING("Unauthenticated.: I", small);   // 잘림
    fr24_parse_error("<html>502 Bad Gateway</html>", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("", buf);
    fr24_parse_error(NULL, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("", buf);
}
