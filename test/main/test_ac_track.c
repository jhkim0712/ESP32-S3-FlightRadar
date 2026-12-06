// map/ac_track.c 단위 테스트: 외삽, 스냅샷 합치기(칸 유지·사라짐·밀어내기), 항적 링 버퍼, 비상 판정.

#include <stdio.h>
#include <string.h>
#include "ac_track.h"
#include "geo.h"
#include "unity.h"

static ac_table_t s_tab;                 // 큰 구조체는 스택에 두지 않는다
static aircraft_snapshot_t s_snap;

static aircraft_t make_ac(const char *hex, double lat, double lon)
{
    aircraft_t a;
    memset(&a, 0, sizeof(a));
    strlcpy(a.hex, hex, sizeof(a.hex));
    a.lat = lat;
    a.lon = lon;
    a.alt_ft = 30000;
    a.has_track = true;
    a.track_deg = 90;
    a.gspeed_kt = 360;      // 185.2 m/s
    return a;
}

static int used_count(void)
{
    int n = 0;
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        n += s_tab.e[i].used;
    }
    return n;
}

TEST_CASE("ac_track: extrapolate", "[ac_track]")
{
    aircraft_t a = make_ac("abc123", 0, 0);
    double lat, lon;
    ac_track_extrapolate(&a, 60, &lat, &lon);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, lat);
    TEST_ASSERT_DOUBLE_WITHIN(1.0, 11112.0, geo_distance_m(0, 0, lat, lon));   // 185.2 m/s x 60 s
    TEST_ASSERT_TRUE(lon > 0);

    double lat2, lon2;
    ac_track_extrapolate(&a, 600, &lat2, &lon2);                 // AC_EXTRAP_MAX_S 로 잘림
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, lon, lon2);

    ac_track_extrapolate(&a, -5, &lat, &lon);                    // 음수 → 그대로
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, lon);
    a.on_ground = true;
    ac_track_extrapolate(&a, 10, &lat, &lon);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, lon);
    a.on_ground = false;
    a.has_track = false;
    ac_track_extrapolate(&a, 10, &lat, &lon);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, lon);
    a.has_track = true;
    a.track_deg = 0;                                             // 북쪽
    ac_track_extrapolate(&a, 10, &lat, &lon);
    TEST_ASSERT_TRUE(lat > 0);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, lon);
}

TEST_CASE("ac_track: merge keeps slots, fades, removes", "[ac_track]")
{
    ac_track_reset(&s_tab);
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.count = 2;
    s_snap.items[0] = make_ac("aaaaaa", 37.0, 126.0);
    s_snap.items[1] = make_ac("bbbbbb", 37.5, 126.5);
    ac_track_merge(&s_tab, &s_snap, 1000);
    int ia = ac_track_find(&s_tab, "aaaaaa"), ib = ac_track_find(&s_tab, "bbbbbb");
    TEST_ASSERT_TRUE(ia >= 0 && ib >= 0 && ia != ib);
    TEST_ASSERT_EQUAL_INT(2, used_count());
    TEST_ASSERT_EQUAL_UINT8(1, s_tab.e[ia].trail_len);
    TEST_ASSERT_EQUAL_UINT8(0, s_tab.e[ia].missed);

    ac_track_merge(&s_tab, &s_snap, 2000);                       // 같은 데이터 → 항적 그대로
    TEST_ASSERT_EQUAL_UINT8(1, s_tab.e[ia].trail_len);

    // A 만 움직여서 온다, B 는 빠짐
    s_snap.count = 1;
    s_snap.items[0] = make_ac("aaaaaa", 37.01, 126.02);
    s_snap.items[0].callsign[0] = 'X';
    ac_track_merge(&s_tab, &s_snap, 3000);
    TEST_ASSERT_EQUAL_INT(ia, ac_track_find(&s_tab, "aaaaaa"));  // 같은 칸
    TEST_ASSERT_EQUAL_STRING("X", s_tab.e[ia].ac.callsign);
    TEST_ASSERT_EQUAL_UINT8(2, s_tab.e[ia].trail_len);
    TEST_ASSERT_EQUAL_UINT8(1, s_tab.e[ib].missed);
    TEST_ASSERT_TRUE(s_tab.e[ib].used);

    ac_track_merge(&s_tab, &s_snap, 4000);
    TEST_ASSERT_EQUAL_UINT8(AC_FADE_POLLS, s_tab.e[ib].missed);  // 아직 반투명으로 남음
    ac_track_merge(&s_tab, &s_snap, 5000);
    TEST_ASSERT_EQUAL_INT(-1, ac_track_find(&s_tab, "bbbbbb"));  // 제거
    TEST_ASSERT_EQUAL_INT(1, used_count());

    // B 가 다시 오면 새 칸(항적 처음부터)
    s_snap.count = 2;
    s_snap.items[1] = make_ac("bbbbbb", 37.5, 126.5);
    ac_track_merge(&s_tab, &s_snap, 6000);
    ib = ac_track_find(&s_tab, "bbbbbb");
    TEST_ASSERT_TRUE(ib >= 0);
    TEST_ASSERT_EQUAL_UINT8(1, s_tab.e[ib].trail_len);

    ac_track_merge(&s_tab, NULL, 7000);                          // NULL = 빈 스냅샷
    TEST_ASSERT_EQUAL_UINT8(1, s_tab.e[ib].missed);
}

TEST_CASE("ac_track: position age and prediction", "[ac_track]")
{
    ac_track_reset(&s_tab);
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.count = 1;
    s_snap.fetched_at = 1000;
    s_snap.items[0] = make_ac("cccccc", 0, 0);
    s_snap.items[0].ts_utc = 990;                                // 응답 시각보다 10초 전에 받은 위치

    const uint32_t now = 3000;                                   // 기준 시각이 0 아래로 감싸져도 맞아야 한다
    ac_track_merge(&s_tab, &s_snap, now);
    const ac_entry_t *e = &s_tab.e[ac_track_find(&s_tab, "cccccc")];
    double lat, lon;
    ac_track_extrapolate(&s_snap.items[0], 10, &lat, &lon);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, geo_lon_to_x(lon, 0), e->x0);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, geo_lat_to_y(lat, 0), e->y0);

    ac_track_predict(&s_tab, now + 5000);
    ac_track_extrapolate(&s_snap.items[0], 15, &lat, &lon);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, geo_lon_to_x(lon, 0), e->x0);

    // 항적은 받은 실제 위치 (외삽 아님)
    ac_point_t pts[AC_TRAIL_MAX];
    TEST_ASSERT_EQUAL_INT(1, ac_track_trail(e, pts));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 128.0f, pts[0].x);
}

TEST_CASE("ac_track: trail ring buffer", "[ac_track]")
{
    ac_track_reset(&s_tab);
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.count = 1;
    for (int k = 0; k < AC_TRAIL_MAX + 5; k++) {
        s_snap.items[0] = make_ac("dddddd", 10.0, 20.0 + k * 0.01);
        ac_track_merge(&s_tab, &s_snap, (uint32_t)k * 10000);
    }
    const ac_entry_t *e = &s_tab.e[ac_track_find(&s_tab, "dddddd")];
    ac_point_t pts[AC_TRAIL_MAX];
    TEST_ASSERT_EQUAL_INT(AC_TRAIL_MAX, ac_track_trail(e, pts));
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, (float)geo_lon_to_x(20.05, 0), pts[0].x);              // 가장 오래된 = 5번째
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, (float)geo_lon_to_x(20.0 + 24 * 0.01, 0), pts[AC_TRAIL_MAX - 1].x);
    for (int i = 1; i < AC_TRAIL_MAX; i++) {
        TEST_ASSERT_TRUE(pts[i].x > pts[i - 1].x);
    }
}

TEST_CASE("ac_track: full table evicts fading entries", "[ac_track]")
{
    ac_track_reset(&s_tab);
    memset(&s_snap, 0, sizeof(s_snap));
    char hex[8];
    s_snap.count = APP_MAX_AIRCRAFT;
    for (int i = 0; i < APP_MAX_AIRCRAFT; i++) {
        snprintf(hex, sizeof(hex), "a%05d", i);
        s_snap.items[i] = make_ac(hex, 1.0, 1.0 + i * 0.001);
    }
    ac_track_merge(&s_tab, &s_snap, 0);
    TEST_ASSERT_EQUAL_INT(APP_MAX_AIRCRAFT, used_count());

    for (int i = 0; i < APP_MAX_AIRCRAFT; i++) {                 // 전부 새 항공기
        snprintf(hex, sizeof(hex), "b%05d", i);
        s_snap.items[i] = make_ac(hex, 2.0, 1.0 + i * 0.001);
    }
    ac_track_merge(&s_tab, &s_snap, 10000);
    TEST_ASSERT_EQUAL_INT(APP_MAX_AIRCRAFT, used_count());
    for (int i = 0; i < APP_MAX_AIRCRAFT; i++) {
        snprintf(hex, sizeof(hex), "b%05d", i);
        int idx = ac_track_find(&s_tab, hex);
        TEST_ASSERT_TRUE(idx >= 0);
        TEST_ASSERT_EQUAL_UINT8(0, s_tab.e[idx].missed);
    }
    TEST_ASSERT_EQUAL_INT(-1, ac_track_find(&s_tab, "a00000"));
    TEST_ASSERT_EQUAL_INT(-1, ac_track_find(&s_tab, ""));
    TEST_ASSERT_EQUAL_INT(-1, ac_track_find(&s_tab, NULL));
}

TEST_CASE("ac_track: emergency", "[ac_track]")
{
    aircraft_t a = make_ac("eeeeee", 0, 0);
    TEST_ASSERT_FALSE(ac_is_emergency(&a));
    strlcpy(a.emergency, "none", sizeof(a.emergency));
    TEST_ASSERT_FALSE(ac_is_emergency(&a));
    strlcpy(a.squawk, "7701", sizeof(a.squawk));
    TEST_ASSERT_FALSE(ac_is_emergency(&a));
    strlcpy(a.squawk, "7700", sizeof(a.squawk));
    TEST_ASSERT_TRUE(ac_is_emergency(&a));
    strlcpy(a.squawk, "7500", sizeof(a.squawk));
    TEST_ASSERT_TRUE(ac_is_emergency(&a));
    strlcpy(a.squawk, "7600", sizeof(a.squawk));
    TEST_ASSERT_TRUE(ac_is_emergency(&a));
    strlcpy(a.squawk, "1200", sizeof(a.squawk));
    strlcpy(a.emergency, "minfuel", sizeof(a.emergency));
    TEST_ASSERT_TRUE(ac_is_emergency(&a));
}
