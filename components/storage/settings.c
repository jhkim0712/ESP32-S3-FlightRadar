// 사용자 설정: NVS namespace "settings" 에 항목별 key 로 저장한다.
// 없는 항목은 menuconfig(Kconfig) 기본값을 쓰므로, 항목이 추가되어도 기존 저장값과 호환된다.
// 주의: NVS 암호화를 켜지 않았으므로 Wi-Fi 비밀번호와 FR24 토큰은 flash 에 평문으로 저장된다.

#include "app_storage.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "esp_check.h"
#include "esp_random.h"
#include "nvs.h"
#include "sdkconfig.h"

#define NS              "settings"
#define KEY_SSID        "ssid"
#define KEY_PASS        "pass"
#define KEY_ROTATION    "rotation"
#define KEY_LANGUAGE    "lang"
#define KEY_AIRPORT     "airport"
#define KEY_POLL        "poll_s"
#define KEY_LIMIT       "limit"
#define KEY_BUDGET      "budget"
#define KEY_ZOOM        "zoom"
#define KEY_TRAILS      "trails"
#define KEY_OFF_EN      "off_en"
#define KEY_OFF_START   "off_start"
#define KEY_OFF_END     "off_end"
#define KEY_TOKEN       "fr24_token"
#define KEY_WEB_PIN     "web_pin"

static const char *TAG = "settings";

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

bool settings_normalize_airport(const char *in, char out[5])
{
    size_t len = in ? strlen(in) : 0;
    if (len < 3 || len > 4) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isalnum((unsigned char)in[i])) {
            return false;
        }
        out[i] = (char)toupper((unsigned char)in[i]);
    }
    out[len] = '\0';
    return true;
}

static void set_defaults(app_settings_t *s)
{
    memset(s, 0, sizeof(*s));
    strlcpy(s->wifi_ssid, CONFIG_APP_WIFI_SSID, sizeof(s->wifi_ssid));
    strlcpy(s->wifi_pass, CONFIG_APP_WIFI_PASSWORD, sizeof(s->wifi_pass));
    s->rotation = UI_ROTATION_0;
    s->language = APP_LANG_KO;
    if (!settings_normalize_airport(CONFIG_APP_DEFAULT_AIRPORT, s->airport_code)) {
        strlcpy(s->airport_code, "RKSI", sizeof(s->airport_code));
    }
    s->poll_interval_s = clamp_int(CONFIG_APP_FR24_POLL_SEC, SETTINGS_POLL_MIN_S, SETTINGS_POLL_MAX_S);
    s->max_aircraft = clamp_int(CONFIG_APP_FR24_LIMIT, 1, SETTINGS_MAX_AIRCRAFT_MAX);
    s->daily_credit_budget = 0;
    s->default_zoom = SETTINGS_ZOOM_DEFAULT;
    s->show_trails = true;
    s->screen_off_enabled = false;
    s->screen_off_start_min = 23 * 60;
    s->screen_off_end_min = 7 * 60;
}

static void get_str(nvs_handle_t h, const char *key, char *out, size_t size)
{
    size_t len = size;
    if (nvs_get_str(h, key, out, &len) != ESP_OK) {
        return;   // 없거나 길이 초과: 기본값 유지
    }
}

// 범위 안의 값만 받아들인다 (범위 밖이면 기본값 유지)
static void get_i32(nvs_handle_t h, const char *key, int lo, int hi, int *out)
{
    int32_t v;
    if (nvs_get_i32(h, key, &v) == ESP_OK && v >= lo && v <= hi) {
        *out = (int)v;
    }
}

esp_err_t settings_load(app_settings_t *out)
{
    set_defaults(out);

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;   // 아직 저장한 적 없음
    }
    ESP_RETURN_ON_ERROR(err, TAG, "open");

    get_str(h, KEY_SSID, out->wifi_ssid, sizeof(out->wifi_ssid));
    get_str(h, KEY_PASS, out->wifi_pass, sizeof(out->wifi_pass));

    char code[8] = "";
    get_str(h, KEY_AIRPORT, code, sizeof(code));
    if (code[0]) {
        settings_normalize_airport(code, out->airport_code);   // 실패하면 기본값 유지
    }

    uint8_t u8;
    if (nvs_get_u8(h, KEY_ROTATION, &u8) == ESP_OK && u8 <= UI_ROTATION_270) {
        out->rotation = (ui_rotation_t)u8;
    }
    if (nvs_get_u8(h, KEY_LANGUAGE, &u8) == ESP_OK && u8 <= APP_LANG_KO) {
        out->language = (app_lang_t)u8;
    }
    if (nvs_get_u8(h, KEY_TRAILS, &u8) == ESP_OK) {
        out->show_trails = u8 != 0;
    }
    if (nvs_get_u8(h, KEY_OFF_EN, &u8) == ESP_OK) {
        out->screen_off_enabled = u8 != 0;
    }
    get_i32(h, KEY_POLL, SETTINGS_POLL_MIN_S, SETTINGS_POLL_MAX_S, &out->poll_interval_s);
    get_i32(h, KEY_LIMIT, 1, SETTINGS_MAX_AIRCRAFT_MAX, &out->max_aircraft);
    get_i32(h, KEY_BUDGET, 0, 100000000, &out->daily_credit_budget);
    get_i32(h, KEY_ZOOM, SETTINGS_ZOOM_MIN, SETTINGS_ZOOM_MAX, &out->default_zoom);
    int v = out->screen_off_start_min;
    get_i32(h, KEY_OFF_START, 0, 24 * 60 - 1, &v);
    out->screen_off_start_min = (int16_t)v;
    v = out->screen_off_end_min;
    get_i32(h, KEY_OFF_END, 0, 24 * 60 - 1, &v);
    out->screen_off_end_min = (int16_t)v;
    nvs_close(h);
    return ESP_OK;
}

esp_err_t settings_save(const app_settings_t *in)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "open");

    esp_err_t err = ESP_OK;
    if (err == ESP_OK) err = nvs_set_str(h, KEY_SSID, in->wifi_ssid);
    if (err == ESP_OK) err = nvs_set_str(h, KEY_PASS, in->wifi_pass);
    if (err == ESP_OK) err = nvs_set_str(h, KEY_AIRPORT, in->airport_code);
    if (err == ESP_OK) err = nvs_set_u8(h, KEY_ROTATION, (uint8_t)in->rotation);
    if (err == ESP_OK) err = nvs_set_u8(h, KEY_LANGUAGE, (uint8_t)in->language);
    if (err == ESP_OK) err = nvs_set_u8(h, KEY_TRAILS, in->show_trails ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u8(h, KEY_OFF_EN, in->screen_off_enabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_POLL, in->poll_interval_s);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_LIMIT, in->max_aircraft);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_BUDGET, in->daily_credit_budget);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_ZOOM, in->default_zoom);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_OFF_START, in->screen_off_start_min);
    if (err == ESP_OK) err = nvs_set_i32(h, KEY_OFF_END, in->screen_off_end_min);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    ESP_RETURN_ON_ERROR(err, TAG, "save");
    ESP_LOGI(TAG, "saved (airport=%s poll=%ds limit=%d rotation=%d lang=%d)", in->airport_code,
             in->poll_interval_s, in->max_aircraft, in->rotation, in->language);
    return ESP_OK;
}

// ---- FR24 토큰 ----

bool settings_fr24_token_valid(const char *token)
{
    if (!token || strlen(token) >= SETTINGS_FR24_TOKEN_MAX) {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)token; *p; p++) {
        if (*p < 0x21 || *p > 0x7E) {
            return false;   // 공백, CR/LF(헤더 주입), 비 ASCII
        }
    }
    return true;
}

void settings_mask_token(const char *token, char *out, size_t size)
{
    if (token && strlen(token) >= 8) {
        snprintf(out, size, "%.4s***", token);
    } else {
        strlcpy(out, "***", size);
    }
}

esp_err_t settings_get_fr24_token(char *out, size_t size)
{
    strlcpy(out, CONFIG_APP_FR24_TOKEN, size);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(err, TAG, "open");
    size_t len = size;
    err = nvs_get_str(h, KEY_TOKEN, out, &len);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        strlcpy(out, CONFIG_APP_FR24_TOKEN, size);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        out[0] = '\0';
    }
    return err;
}

esp_err_t settings_set_fr24_token(const char *token)
{
    ESP_RETURN_ON_FALSE(token && (token[0] == '\0' || settings_fr24_token_valid(token)), ESP_ERR_INVALID_ARG, TAG,
                        "token format");
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "open");
    // 빈 문자열도 저장한다: 지운 뒤 Kconfig 개발용 토큰으로 되돌아가지 않게
    esp_err_t err = nvs_set_str(h, KEY_TOKEN, token);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    ESP_RETURN_ON_ERROR(err, TAG, "save token");
    char masked[12];
    settings_mask_token(token, masked, sizeof(masked));
    ESP_LOGI(TAG, "FR24 token %s", token[0] ? masked : "removed");
    return ESP_OK;
}

esp_err_t settings_get_web_pin(char *out, size_t size)
{
    ESP_RETURN_ON_FALSE(size >= 7, ESP_ERR_INVALID_SIZE, TAG, "pin buffer");
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "open");

    size_t len = size;
    esp_err_t err = nvs_get_str(h, KEY_WEB_PIN, out, &len);
    if (err != ESP_OK || strlen(out) != 6) {
        snprintf(out, size, "%06u", (unsigned)(esp_random() % 1000000));
        err = nvs_set_str(h, KEY_WEB_PIN, out);
        if (err == ESP_OK) err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

// ---- 구조체 캐시 ----

esp_err_t settings_get_blob(const char *key, void *out, size_t size)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_ERROR(err, TAG, "open");
    size_t len = 0;
    err = nvs_get_blob(h, key, NULL, &len);
    if (err == ESP_OK && len == size) {
        err = nvs_get_blob(h, key, out, &len);
    } else if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_ERR_NOT_FOUND;   // 없음 또는 구조체 크기가 바뀜
    }
    nvs_close(h);
    return err;
}

esp_err_t settings_set_blob(const char *key, const void *data, size_t size)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_blob(h, key, data, size);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
