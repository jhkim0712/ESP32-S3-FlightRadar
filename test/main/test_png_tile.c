// map/png_tile.c 단위 테스트: 팔레트(8·4비트)/RGB/RGBA 디코딩, 모든 행 필터, IDAT 여러 개, 어둡게 변환, 잘못된 입력.
// 픽스처는 test/fixtures/make_png_fixtures.py 로 만든다 (아래 픽셀 식과 같아야 한다).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "png_tile.h"
#include "unity.h"

#define TILE    256

extern const uint8_t pal8_start[]  asm("_binary_tile_pal8_png_start");
extern const uint8_t pal8_end[]    asm("_binary_tile_pal8_png_end");
extern const uint8_t pal4_start[]  asm("_binary_tile_pal4_png_start");
extern const uint8_t pal4_end[]    asm("_binary_tile_pal4_png_end");
extern const uint8_t rgb_start[]   asm("_binary_tile_rgb_png_start");
extern const uint8_t rgb_end[]     asm("_binary_tile_rgb_png_end");
extern const uint8_t rgba_start[]  asm("_binary_tile_rgba_png_start");
extern const uint8_t rgba_end[]    asm("_binary_tile_rgba_png_end");
extern const uint8_t small_start[] asm("_binary_tile_small_png_start");
extern const uint8_t small_end[]   asm("_binary_tile_small_png_end");

static const uint8_t k_pal4[4][3] = { { 242, 239, 233 }, { 170, 211, 223 }, { 255, 255, 255 }, { 232, 146, 162 } };

typedef void (*expect_fn)(int x, int y, uint8_t *r, uint8_t *g, uint8_t *b);

static void exp_pal8(int x, int y, uint8_t *r, uint8_t *g, uint8_t *b)
{
    const uint8_t *c = k_pal4[((x >> 6) + (y >> 6)) & 3];
    *r = c[0];
    *g = c[1];
    *b = c[2];
}

static void exp_pal4(int x, int y, uint8_t *r, uint8_t *g, uint8_t *b)
{
    int i = (x + y) & 15;
    *r = *g = (uint8_t)(i * 17);
    *b = (uint8_t)(255 - i * 17);
}

static void exp_rgb(int x, int y, uint8_t *r, uint8_t *g, uint8_t *b)
{
    *r = (uint8_t)x;
    *g = (uint8_t)y;
    *b = (uint8_t)((x * 2 + y) & 255);
}

static void exp_rgba(int x, int y, uint8_t *r, uint8_t *g, uint8_t *b)
{
    *r = (uint8_t)y;
    *g = (uint8_t)x;
    *b = 77;
}

static uint8_t *tile_buf(void)
{
    uint8_t *p = heap_caps_malloc(TILE * TILE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = malloc(TILE * TILE * 2);
    }
    TEST_ASSERT_NOT_NULL(p);
    return p;
}

static void check(const uint8_t *start, const uint8_t *end, expect_fn fn, bool darken)
{
    uint8_t *dst = tile_buf();
    TEST_ASSERT_EQUAL(ESP_OK, png_tile_decode(start, (size_t)(end - start), dst, darken));
    for (int y = 0; y < TILE; y++) {
        for (int x = 0; x < TILE; x++) {
            uint8_t r, g, b;
            fn(x, y, &r, &g, &b);
            if (darken) {
                png_tile_darken(&r, &g, &b);
            }
            uint16_t want = png_tile_rgb565(r, g, b);
            uint16_t got = (uint16_t)(dst[(y * TILE + x) * 2] | dst[(y * TILE + x) * 2 + 1] << 8);   // LE
            if (want != got) {
                free(dst);
                char msg[48];
                snprintf(msg, sizeof(msg), "pixel %d,%d", x, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
    free(dst);
}

TEST_CASE("png tile: palette 8 bit, all filters, split IDAT", "[png]")
{
    check(pal8_start, pal8_end, exp_pal8, false);
}

TEST_CASE("png tile: palette 4 bit", "[png]")
{
    check(pal4_start, pal4_end, exp_pal4, false);
}

TEST_CASE("png tile: RGB and RGBA", "[png]")
{
    check(rgb_start, rgb_end, exp_rgb, false);
    check(rgba_start, rgba_end, exp_rgba, false);
}

TEST_CASE("png tile: darken", "[png]")
{
    uint8_t r = 255, g = 255, b = 255;   // 흰 땅/도로 → 거의 검정 + 남색
    png_tile_darken(&r, &g, &b);
    TEST_ASSERT_EQUAL_UINT8(0, r);
    TEST_ASSERT_EQUAL_UINT8(0, g);
    TEST_ASSERT_EQUAL_UINT8(16, b);

    r = 242, g = 239, b = 233;           // OSM 땅색
    png_tile_darken(&r, &g, &b);
    TEST_ASSERT_EQUAL_UINT8(16, r);
    TEST_ASSERT_EQUAL_UINT8(14, g);
    TEST_ASSERT_EQUAL_UINT8(24, b);

    r = 170, g = 211, b = 223;           // OSM 바다색 → 짙은 청록 (색조 유지: 파랑 > 초록 > 빨강)
    png_tile_darken(&r, &g, &b);
    TEST_ASSERT_EQUAL_UINT8(21, r);
    TEST_ASSERT_EQUAL_UINT8(57, g);
    TEST_ASSERT_EQUAL_UINT8(84, b);

    check(pal8_start, pal8_end, exp_pal8, true);
}

TEST_CASE("png tile: rejects bad input", "[png]")
{
    uint8_t *dst = tile_buf();
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, png_tile_decode(small_start, (size_t)(small_end - small_start), dst, false));

    size_t len = (size_t)(pal8_end - pal8_start);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, png_tile_decode(pal8_start, len / 2, dst, false));   // 잘림
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, png_tile_decode(pal8_start, 7, dst, false));

    uint8_t *bad = malloc(len);
    TEST_ASSERT_NOT_NULL(bad);
    memcpy(bad, pal8_start, len);
    bad[len - 20] ^= 0x5A;   // 압축 데이터 끝부분(adler32 근처) 손상
    TEST_ASSERT_NOT_EQUAL(ESP_OK, png_tile_decode(bad, len, dst, false));

    memcpy(bad, pal8_start, len);
    bad[8 + 8 + 12] = 1;     // IHDR 인터레이스 = 1
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, png_tile_decode(bad, len, dst, false));
    free(bad);
    free(dst);
}
