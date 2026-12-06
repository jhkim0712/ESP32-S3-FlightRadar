// PNG 타일 디코더 (png_tile.h). 청크 확인 → IDAT 를 ROM tinfl 로 압축 해제 → 행 필터 복원 → RGB565.
// 입력은 네트워크에서 받은 데이터이므로 모든 길이·색인을 검사한다.

#include "png_tile.h"

#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "miniz.h"

#define PNG_W           256
#define PNG_H           256

static const uint8_t k_sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

typedef struct {
    uint8_t bit_depth, color_type;
    uint8_t plte[256][3];
    int     plte_n;
    size_t  first_idat;     // 첫 IDAT 청크 위치
    size_t  last_idat;      // 마지막 IDAT 청크 위치 (이후 입력 없음)
} png_info_t;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void *big_alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}

static int channels(uint8_t color_type)
{
    switch (color_type) {
    case 0: return 1;   // 회색
    case 2: return 3;   // RGB
    case 3: return 1;   // 팔레트
    case 4: return 2;   // 회색 + 알파
    case 6: return 4;   // RGBA
    default: return 0;
    }
}

// 청크를 훑어 헤더·팔레트·IDAT 위치를 찾는다
static esp_err_t scan_chunks(const uint8_t *png, size_t len, png_info_t *info)
{
    if (len < sizeof(k_sig) || memcmp(png, k_sig, sizeof(k_sig)) != 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    bool have_ihdr = false, have_idat = false;
    size_t pos = sizeof(k_sig);
    while (pos + 12 <= len) {
        uint32_t clen = be32(png + pos);
        const uint8_t *type = png + pos + 4;
        const uint8_t *data = png + pos + 8;
        if (clen > len - pos - 12) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        if (!have_ihdr && memcmp(type, "IHDR", 4) != 0) {
            return ESP_ERR_INVALID_RESPONSE;   // IHDR 이 맨 앞이어야 한다
        }
        if (memcmp(type, "IHDR", 4) == 0) {
            if (clen != 13 || have_ihdr) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            have_ihdr = true;
            if (be32(data) != PNG_W || be32(data + 4) != PNG_H) {
                return ESP_ERR_INVALID_ARG;
            }
            info->bit_depth = data[8];
            info->color_type = data[9];
            if (data[10] != 0 || data[11] != 0) {
                return ESP_ERR_INVALID_RESPONSE;   // 압축·필터 방식은 0 하나뿐
            }
            if (data[12] != 0) {
                return ESP_ERR_NOT_SUPPORTED;      // 인터레이스
            }
            bool ok = info->color_type == 3
                      ? (info->bit_depth == 1 || info->bit_depth == 2 || info->bit_depth == 4 || info->bit_depth == 8)
                      : (channels(info->color_type) > 0 && info->bit_depth == 8);
            if (!ok) {
                return ESP_ERR_NOT_SUPPORTED;
            }
        } else if (memcmp(type, "PLTE", 4) == 0) {
            if (clen % 3 != 0 || clen > sizeof(info->plte)) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            info->plte_n = (int)(clen / 3);
            memcpy(info->plte, data, clen);
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (!have_idat) {
                info->first_idat = pos;
            }
            have_idat = true;
            info->last_idat = pos;
        } else if (memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + clen;
    }
    if (!have_ihdr || !have_idat || (info->color_type == 3 && info->plte_n == 0)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

// IDAT 청크들을 이어서 raw(필터 바이트 포함 스캔라인)로 압축 해제한다
static esp_err_t inflate_idat(const uint8_t *png, const png_info_t *info, uint8_t *raw, size_t raw_size)
{
    tinfl_decompressor *d = big_alloc(sizeof(*d));
    if (!d) {
        return ESP_ERR_NO_MEM;
    }
    tinfl_init(d);
    size_t out_pos = 0;
    bool done = false;
    esp_err_t err = ESP_OK;
    for (size_t pos = info->first_idat; pos <= info->last_idat && !done && err == ESP_OK;) {
        uint32_t clen = be32(png + pos);
        bool idat = memcmp(png + pos + 4, "IDAT", 4) == 0;
        const uint8_t *in = png + pos + 8;
        size_t left = idat ? clen : 0;
        mz_uint32 flags = TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF;
        if (pos != info->last_idat) {
            flags |= TINFL_FLAG_HAS_MORE_INPUT;
        }
        while (idat) {
            size_t in_sz = left, out_sz = raw_size - out_pos;
            tinfl_status st = tinfl_decompress(d, in, &in_sz, raw, raw + out_pos, &out_sz, flags);
            in += in_sz;
            left -= in_sz;
            out_pos += out_sz;
            if (st == TINFL_STATUS_DONE) {
                done = true;
                break;
            }
            if (st != TINFL_STATUS_NEEDS_MORE_INPUT || pos == info->last_idat) {
                err = ESP_ERR_INVALID_RESPONSE;   // 손상, 버퍼보다 큼, 또는 마지막 청크에서 끝나지 않음
                break;
            }
            if (left == 0) {
                break;   // 다음 IDAT 로
            }
            if (in_sz == 0 && out_sz == 0) {
                err = ESP_ERR_INVALID_RESPONSE;   // 진행이 없다 (무한 반복 방지)
                break;
            }
        }
        pos += 12 + clen;   // scan_chunks 에서 범위를 확인했다
    }
    free(d);
    if (err == ESP_OK && (!done || out_pos != raw_size)) {
        err = ESP_ERR_INVALID_RESPONSE;
    }
    return err;
}

static uint8_t paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) {
        return (uint8_t)a;
    }
    return (uint8_t)(pb <= pc ? b : c);
}

// 행 필터(None/Sub/Up/Average/Paeth) 복원. raw 의 각 행 = 필터 바이트 1 + stride
static bool unfilter(uint8_t *raw, size_t stride, size_t bpp)
{
    const uint8_t *prev = NULL;
    for (int y = 0; y < PNG_H; y++) {
        uint8_t *row = raw + (size_t)y * (stride + 1);
        uint8_t *cur = row + 1;
        switch (row[0]) {
        case 0:
            break;
        case 1:
            for (size_t i = bpp; i < stride; i++) {
                cur[i] += cur[i - bpp];
            }
            break;
        case 2:
            if (prev) {
                for (size_t i = 0; i < stride; i++) {
                    cur[i] += prev[i];
                }
            }
            break;
        case 3:
            for (size_t i = 0; i < stride; i++) {
                int a = i >= bpp ? cur[i - bpp] : 0;
                int b = prev ? prev[i] : 0;
                cur[i] += (uint8_t)((a + b) >> 1);
            }
            break;
        case 4:
            for (size_t i = 0; i < stride; i++) {
                int a = i >= bpp ? cur[i - bpp] : 0;
                int b = prev ? prev[i] : 0;
                int c = prev && i >= bpp ? prev[i - bpp] : 0;
                cur[i] += paeth(a, b, c);
            }
            break;
        default:
            return false;
        }
        prev = cur;
    }
    return true;
}

void png_tile_darken(uint8_t *r, uint8_t *g, uint8_t *b)
{
    int l = (*r * 77 + *g * 150 + *b * 29) >> 8;   // 밝기 (0..255)
    int d = 255 - 2 * l;                            // 밝기를 뒤집는 만큼 세 채널에 같이 더한다 → 색조 유지
    int c[3] = { *r + d, *g + d, *b + d };
    for (int i = 0; i < 3; i++) {
        c[i] = c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i];
        c[i] = c[i] * 7 / 8;
    }
    c[2] += 16;   // 남색 바탕 (ui_theme 의 지도 배경색 계열)
    *r = (uint8_t)c[0];
    *g = (uint8_t)c[1];
    *b = (uint8_t)(c[2] > 255 ? 255 : c[2]);
}

static void convert(const png_info_t *info, const uint8_t *raw, size_t stride, uint8_t *dst, bool darken)
{
    const int bd = info->bit_depth;
    for (int y = 0; y < PNG_H; y++) {
        const uint8_t *row = raw + (size_t)y * (stride + 1) + 1;
        uint8_t *out = dst + (size_t)y * PNG_W * 2;
        for (int x = 0; x < PNG_W; x++) {
            uint8_t r, g, b;
            switch (info->color_type) {
            case 0:
                r = g = b = row[x];
                break;
            case 2:
                r = row[x * 3];
                g = row[x * 3 + 1];
                b = row[x * 3 + 2];
                break;
            case 4:
                r = g = b = row[x * 2];
                break;
            case 6:
                r = row[x * 4];
                g = row[x * 4 + 1];
                b = row[x * 4 + 2];
                break;
            default: {   // 3: 팔레트
                int idx;
                if (bd == 8) {
                    idx = row[x];
                } else {
                    int bit = x * bd;
                    idx = (row[bit >> 3] >> (8 - bd - (bit & 7))) & ((1 << bd) - 1);
                }
                if (idx < info->plte_n) {
                    r = info->plte[idx][0];
                    g = info->plte[idx][1];
                    b = info->plte[idx][2];
                } else {
                    r = g = b = 0;
                }
                break;
            }
            }
            if (darken) {
                png_tile_darken(&r, &g, &b);
            }
            uint16_t c = png_tile_rgb565(r, g, b);
            out[x * 2] = (uint8_t)(c & 0xFF);
            out[x * 2 + 1] = (uint8_t)(c >> 8);
        }
    }
}

esp_err_t png_tile_decode(const uint8_t *png, size_t len, uint8_t *dst, bool darken)
{
    if (!png || !dst) {
        return ESP_ERR_INVALID_ARG;
    }
    png_info_t *info = calloc(1, sizeof(*info));
    if (!info) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = scan_chunks(png, len, info);
    uint8_t *raw = NULL;
    size_t stride = 0;
    if (err == ESP_OK) {
        size_t bits = (size_t)channels(info->color_type) * info->bit_depth;
        stride = (PNG_W * bits + 7) / 8;
        size_t raw_size = (stride + 1) * PNG_H;
        raw = big_alloc(raw_size);
        err = raw ? inflate_idat(png, info, raw, raw_size) : ESP_ERR_NO_MEM;
        if (err == ESP_OK && !unfilter(raw, stride, bits >= 8 ? bits / 8 : 1)) {
            err = ESP_ERR_INVALID_RESPONSE;
        }
    }
    if (err == ESP_OK) {
        convert(info, raw, stride, dst, darken);
    }
    free(raw);
    free(info);
    return err;
}
