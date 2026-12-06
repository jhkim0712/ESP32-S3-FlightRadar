// storage/settings_logic.c 단위 테스트: 최근 공항 목록 (맨 앞으로, 중복 제거, 최대 5개), 화면 꺼짐 예약 시간 판정.

#include <string.h>
#include "app_storage.h"
#include "unity.h"

static void expect(const recent_airports_t *r, const char *const codes[SETTINGS_RECENT_AIRPORTS])
{
    for (int i = 0; i < SETTINGS_RECENT_AIRPORTS; i++) {
        TEST_ASSERT_EQUAL_STRING(codes[i], r->code[i]);
    }
}

TEST_CASE("recent airports: push, dedupe, cap", "[storage]")
{
    recent_airports_t r;
    memset(&r, 0, sizeof(r));

    TEST_ASSERT_TRUE(recent_airports_push(&r, "RKSI"));
    TEST_ASSERT_FALSE(recent_airports_push(&r, "RKSI"));          // 이미 맨 앞
    TEST_ASSERT_TRUE(recent_airports_push(&r, "RKSS"));
    TEST_ASSERT_TRUE(recent_airports_push(&r, "RJTT"));
    expect(&r, (const char *const[]){ "RJTT", "RKSS", "RKSI", "", "" });

    TEST_ASSERT_TRUE(recent_airports_push(&r, "RKSI"));           // 뒤에 있던 것 → 맨 앞, 나머지 순서 유지
    expect(&r, (const char *const[]){ "RKSI", "RJTT", "RKSS", "", "" });

    TEST_ASSERT_TRUE(recent_airports_push(&r, "EGLL"));
    TEST_ASSERT_TRUE(recent_airports_push(&r, "KJFK"));
    TEST_ASSERT_TRUE(recent_airports_push(&r, "LFPG"));           // 6번째 → 가장 오래된 RKSS 삭제
    expect(&r, (const char *const[]){ "LFPG", "KJFK", "EGLL", "RKSI", "RJTT" });

    TEST_ASSERT_TRUE(recent_airports_push(&r, "RJTT"));           // 마지막 칸 → 맨 앞
    expect(&r, (const char *const[]){ "RJTT", "LFPG", "KJFK", "EGLL", "RKSI" });

    TEST_ASSERT_FALSE(recent_airports_push(&r, ""));
    TEST_ASSERT_FALSE(recent_airports_push(&r, NULL));
    TEST_ASSERT_FALSE(recent_airports_push(&r, "ABCDE"));         // 5자 이상
    expect(&r, (const char *const[]){ "RJTT", "LFPG", "KJFK", "EGLL", "RKSI" });
}

TEST_CASE("screen off schedule", "[storage]")
{
    // 같은 날 안: 13:00–14:30
    TEST_ASSERT_FALSE(settings_screen_off_at(true, 780, 870, 779));
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 780, 870, 780));
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 780, 870, 869));
    TEST_ASSERT_FALSE(settings_screen_off_at(true, 780, 870, 870));   // 끝 시각은 켜짐
    // 자정을 넘김: 23:00–07:00
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 1380, 420, 1380));
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 1380, 420, 1439));
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 1380, 420, 0));
    TEST_ASSERT_TRUE(settings_screen_off_at(true, 1380, 420, 419));
    TEST_ASSERT_FALSE(settings_screen_off_at(true, 1380, 420, 420));
    TEST_ASSERT_FALSE(settings_screen_off_at(true, 1380, 420, 720));
    // 꺼져 있음 / 시작 = 끝
    TEST_ASSERT_FALSE(settings_screen_off_at(false, 1380, 420, 0));
    TEST_ASSERT_FALSE(settings_screen_off_at(true, 600, 600, 600));
}
