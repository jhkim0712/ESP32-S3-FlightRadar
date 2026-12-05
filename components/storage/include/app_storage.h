// 내부 LittleFS(/storage) 마운트와 NVS 기반 사용자 설정.
// SD 카드 하드웨어 마운트는 board_sdcard_mount() 가 담당한다.
// 스레드 안전성: NVS 접근 함수는 어느 태스크에서나 호출할 수 있지만 flash 를 쓰므로
// 스택이 내부 RAM 에 있는 태스크에서 호출해야 한다.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_LFS_MOUNT_POINT "/storage"   // 폰트(ttf)

// UI 언어. 한글 폰트(/storage/fonts)를 불러오지 못하면 UI 는 영어로 표시한다.
typedef enum { APP_LANG_EN = 0, APP_LANG_KO = 1 } app_lang_t;

// 화면 회전 (터치 좌표도 LVGL 이 함께 변환). 변경 시 재부팅 후 적용.
//   0      : 800x480, 프레임버퍼 2개에 직접 렌더링 + tearing 방지
//   90/270 : 480x800, 부분 버퍼 → RGB 드라이버가 회전 복사 (프레임버퍼 1개)
//   180    : 800x480, 90/270 과 같은 방식
typedef enum {
    UI_ROTATION_0   = 0,
    UI_ROTATION_90  = 1,
    UI_ROTATION_180 = 2,
    UI_ROTATION_270 = 3,
} ui_rotation_t;

// 값 범위 (기기/웹 설정 검증과 NVS 로드에 같이 쓴다)
#define SETTINGS_POLL_MIN_S         5
#define SETTINGS_POLL_MAX_S         120
#define SETTINGS_MAX_AIRCRAFT_MAX   150     // APP_MAX_AIRCRAFT 와 같게
#define SETTINGS_ZOOM_MIN           6
#define SETTINGS_ZOOM_MAX           12
#define SETTINGS_ZOOM_DEFAULT       9

typedef struct {
    char          wifi_ssid[33];
    char          wifi_pass[65];
    ui_rotation_t rotation;
    app_lang_t    language;
    char          airport_code[5];       // IATA(3) 또는 ICAO(4), 대문자
    int           poll_interval_s;       // SETTINGS_POLL_MIN_S..MAX_S
    int           max_aircraft;          // 1회 요청 limit, 1..SETTINGS_MAX_AIRCRAFT_MAX
    int           daily_credit_budget;   // 0 = 무제한
    int           default_zoom;          // SETTINGS_ZOOM_MIN..MAX
    bool          show_trails;
    bool          screen_off_enabled;    // 화면 꺼짐 예약
    int16_t       screen_off_start_min;  // 0..1439 (현지 시각, 분)
    int16_t       screen_off_end_min;    // 0..1439. start > end 면 자정을 넘김
} app_settings_t;

esp_err_t storage_init(void);                       // LittleFS 마운트 (실패 시 포맷)
esp_err_t settings_load(app_settings_t *out);       // NVS 값, 없으면 Kconfig 기본값
esp_err_t settings_save(const app_settings_t *in);

// 공항 코드 검사: 영문/숫자 3–4자. 소문자는 대문자로 바꿔 out 에 넣는다 (out 크기 >= 5).
bool settings_normalize_airport(const char *in, char out[5]);

// FR24 API 토큰. app_settings_t 와 따로 둔다 (길고, 설정 구조체는 자주 복사되므로).
// 로그·웹 응답·화면에 평문으로 출력하지 않는다.
#define SETTINGS_FR24_TOKEN_MAX     256     // NUL 포함
esp_err_t settings_get_fr24_token(char *out, size_t size);   // 없으면 Kconfig 값 (보통 "")
esp_err_t settings_set_fr24_token(const char *token);        // "" = 삭제
// HTTP 헤더에 들어가므로 출력 가능한 ASCII(공백·제어문자 제외)만 허용한다.
bool      settings_fr24_token_valid(const char *token);
// 로그용 마스킹: 앞 4자리 + "***" (짧으면 "***")
void      settings_mask_token(const char *token, char *out, size_t size);

// 다른 컴포넌트의 고정 크기 구조체 캐시 (예: 마지막 공항 정보). 저장된 크기가 다르면 ESP_ERR_NOT_FOUND
// (구조체가 바뀐 펌웨어로 업데이트한 경우 옛 캐시를 무시하기 위함). key 는 15자 이하.
esp_err_t settings_get_blob(const char *key, void *out, size_t size);
esp_err_t settings_set_blob(const char *key, const void *data, size_t size);

// 웹 설정 페이지 접속 PIN (6자리 숫자). 처음 호출할 때 무작위로 만들어 NVS 에 저장한다.
esp_err_t settings_get_web_pin(char *out, size_t size);    // size >= 7

#ifdef __cplusplus
}
#endif
