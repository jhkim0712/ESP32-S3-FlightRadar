// 256x256 PNG 타일 → RGB565 리틀엔디언 raw 변환 (온라인 타일용, 순수 함수).
// 압축 해제는 ESP32-S3 ROM 의 tinfl(miniz) 을 쓰므로 별도 라이브러리가 필요 없다.
// 지원: 비인터레이스, 8비트 회색/RGB/회색+알파/RGBA, 1·2·4·8비트 팔레트 (타일 서버가 주는 형식).
// 알파와 tRNS 는 무시한다 (지도 타일은 불투명).
//
// 스레드 안전성: 전역 상태가 없어 어느 태스크에서나 호출할 수 있다. 작업 메모리(약 11KB + 압축 해제 버퍼)는
// 호출 중에 PSRAM 에서 잡고 돌려준다.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// png(len 바이트)를 dst(256*256*2 바이트, RGB565 LE)로 디코딩한다. darken: 레이더용 어두운 색으로 변환.
// ESP_ERR_INVALID_ARG: 크기가 256x256 이 아님, ESP_ERR_NOT_SUPPORTED: 지원하지 않는 형식,
// ESP_ERR_INVALID_RESPONSE: 손상된 파일, ESP_ERR_NO_MEM: 메모리 부족
esp_err_t png_tile_decode(const uint8_t *png, size_t len, uint8_t *dst, bool darken);

// 밝은 지도 색을 어둡게 바꾼다: 밝기를 뒤집고(색조 유지) 조금 어둡게 한 뒤 남색을 더한다.
// 흰 땅 → 거의 검정, 하늘색 바다 → 짙은 청록, 진한 도로색 → 어두운 같은 계열 색.
void png_tile_darken(uint8_t *r, uint8_t *g, uint8_t *b);

static inline uint16_t png_tile_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

#ifdef __cplusplus
}
#endif
