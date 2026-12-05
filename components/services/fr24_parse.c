// Flightradar24 API 응답 파서와 요청 문자열 도우미 (fr24_parse.h). ESP-IDF 에 의존하지 않는다.
// API 응답의 선택 필드는 빠지거나 null 일 수 있고, 문자열 길이도 믿지 않는다 (잘라서 복사).

#include "fr24_parse.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---- 문자열 / 숫자 도우미 ----

// size 안에 들어가게 자르되 UTF-8 문자 중간에서 자르지 않는다
static void copy_utf8(char *out, size_t size, const char *src)
{
    if (size == 0) {
        return;
    }
    size_t len = strlen(src);
    if (len >= size) {
        len = size - 1;
        while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) {
            len--;   // src[len] 이 다음 문자의 이어지는 바이트면 그 문자 시작 전까지 줄인다
        }
    }
    memcpy(out, src, len);
    out[len] = '\0';
}

// 문자열 필드 → out. 없거나 null 이거나 문자열이 아니면 "".
static void get_str(const cJSON *obj, const char *key, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    const char *s = cJSON_GetStringValue(item);
    copy_utf8(out, size, s ? s : "");
}

static bool get_num(const cJSON *obj, const char *key, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) {
        return false;
    }
    *out = item->valuedouble;
    return true;
}

static long clamp_long(double v, long lo, long hi)
{
    if (v < (double)lo) {
        return lo;
    }
    if (v > (double)hi) {
        return hi;
    }
    return lround(v);
}

static bool valid_lat_lon(double lat, double lon)
{
    return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

// ---- 시각 ----

time_t fr24_days_to_epoch(int year, int month, int day, int hour, int min, int sec)
{
    // H. Hinnant, days_from_civil: 그레고리력 날짜 → 1970-01-01 부터의 일 수
    int y = year - (month <= 2 ? 1 : 0);
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long mp = month > 2 ? month - 3 : month + 9;
    long doy = (153 * mp + 2) / 5 + day - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long days = era * 146097 + doe - 719468;
    return (time_t)days * 86400 + (time_t)hour * 3600 + (time_t)min * 60 + sec;
}

static bool read_digits(const char **p, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        char c = (*p)[i];
        if (c < '0' || c > '9') {
            return false;
        }
        v = v * 10 + (c - '0');
    }
    *p += n;
    *out = v;
    return true;
}

static bool expect(const char **p, char c)
{
    if (**p != c) {
        return false;
    }
    (*p)++;
    return true;
}

static int days_in_month(int year, int month)
{
    static const int k_days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : k_days[month - 1];
}

bool fr24_parse_iso8601(const char *s, time_t *out)
{
    if (!s) {
        return false;
    }
    const char *p = s;
    int y, mo, d, h, mi, sec;
    if (!read_digits(&p, 4, &y) || !expect(&p, '-') || !read_digits(&p, 2, &mo) || !expect(&p, '-') ||
        !read_digits(&p, 2, &d)) {
        return false;
    }
    if (*p != 'T' && *p != ' ') {
        return false;
    }
    p++;
    if (!read_digits(&p, 2, &h) || !expect(&p, ':') || !read_digits(&p, 2, &mi) || !expect(&p, ':') ||
        !read_digits(&p, 2, &sec)) {
        return false;
    }
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > days_in_month(y, mo) || h > 23 || mi > 59 || sec > 60) {
        return false;
    }
    if (*p == '.') {   // 소수 초는 버린다
        p++;
        if (*p < '0' || *p > '9') {
            return false;
        }
        while (*p >= '0' && *p <= '9') {
            p++;
        }
    }
    long offset_s = 0;
    if (*p == 'Z' || *p == 'z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        int sign = *p == '-' ? -1 : 1;
        int oh, om = 0;
        p++;
        if (!read_digits(&p, 2, &oh)) {
            return false;
        }
        if (*p == ':') {
            p++;
        }
        if (*p && !read_digits(&p, 2, &om)) {
            return false;
        }
        if (oh > 23 || om > 59) {
            return false;
        }
        offset_s = sign * (oh * 3600L + om * 60L);
    }   // 오프셋이 없으면 UTC 로 본다 (API 는 항상 Z 를 붙인다)
    if (*p != '\0') {
        return false;
    }
    *out = fr24_days_to_epoch(y, mo, d, h, mi, sec) - offset_s;
    return true;
}

// ---- bounds ----

// 소수 3자리 고정소수점 (printf 의 부동소수점 지원 여부와 무관하게)
static int fmt_milli(char *out, size_t size, long milli)
{
    long a = labs(milli);
    return snprintf(out, size, "%s%ld.%03ld", milli < 0 ? "-" : "", a / 1000, a % 1000);
}

bool fr24_format_bounds(const geo_bounds_t *b, char *out, size_t size)
{
    if (!b || !valid_lat_lon(b->north, b->west) || !valid_lat_lon(b->south, b->east)) {
        return false;
    }
    long v[4] = { lround(b->north * 1000.0), lround(b->south * 1000.0),
                  lround(b->west * 1000.0), lround(b->east * 1000.0) };
    if (v[0] <= v[1]) {
        return false;   // API 조건: north > south (반올림 뒤에도)
    }
    size_t pos = 0;
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            if (pos + 1 >= size) {
                return false;
            }
            out[pos++] = ',';
        }
        int n = fmt_milli(out + pos, size - pos, v[i]);
        if (n < 0 || (size_t)n >= size - pos) {
            return false;
        }
        pos += (size_t)n;
    }
    return true;
}

geo_bounds_t fr24_bounds_around(double lat, double lon, int zoom, int width_px, int height_px, double margin)
{
    const double max_lat = 85.05112878;
    double world = 256.0 * pow(2.0, zoom);
    double lat_r = (lat > max_lat ? max_lat : lat < -max_lat ? -max_lat : lat) * M_PI / 180.0;
    double cx = (lon + 180.0) / 360.0 * world;
    double cy = (1.0 - log(tan(lat_r) + 1.0 / cos(lat_r)) / M_PI) / 2.0 * world;
    double hw = width_px / 2.0 * (1.0 + margin);
    double hh = height_px / 2.0 * (1.0 + margin);

    geo_bounds_t b;
    b.west = (cx - hw) / world * 360.0 - 180.0;
    b.east = (cx + hw) / world * 360.0 - 180.0;
    b.north = atan(sinh(M_PI * (1.0 - 2.0 * (cy - hh) / world))) * 180.0 / M_PI;
    b.south = atan(sinh(M_PI * (1.0 - 2.0 * (cy + hh) / world))) * 180.0 / M_PI;
    if (b.west < -180.0) b.west = -180.0;
    if (b.east > 180.0) b.east = 180.0;
    if (b.north > max_lat) b.north = max_lat;
    if (b.south < -max_lat) b.south = -max_lat;
    return b;
}

// ---- 공항 ----

bool fr24_parse_airport(const char *json, airport_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    get_str(root, "iata", out->iata, sizeof(out->iata));
    get_str(root, "icao", out->icao, sizeof(out->icao));
    get_str(root, "name", out->name, sizeof(out->name));
    get_str(root, "city", out->city, sizeof(out->city));
    const cJSON *country = cJSON_GetObjectItemCaseSensitive(root, "country");
    get_str(country, "code", out->country_code, sizeof(out->country_code));
    get_str(country, "name", out->country_name, sizeof(out->country_name));
    const cJSON *tz = cJSON_GetObjectItemCaseSensitive(root, "timezone");
    get_str(tz, "name", out->tz_name, sizeof(out->tz_name));
    double v;
    if (get_num(tz, "offset", &v)) {
        out->tz_offset_s = (int32_t)clamp_long(v, -14 * 3600, 14 * 3600);
    }
    if (get_num(root, "elevation", &v)) {
        out->elevation_ft = (int32_t)clamp_long(v, -2000, 30000);
    }
    bool ok = get_num(root, "lat", &out->lat) && get_num(root, "lon", &out->lon) &&
              valid_lat_lon(out->lat, out->lon) && (out->icao[0] || out->iata[0]);

    const cJSON *runways = cJSON_GetObjectItemCaseSensitive(root, "runways");
    const cJSON *rw;
    const cJSON *rw_list = cJSON_IsArray(runways) ? runways : NULL;   // 매크로가 인자를 괄호로 감싸지 않는다
    cJSON_ArrayForEach(rw, rw_list) {
        if (out->runway_count >= APP_MAX_RUNWAYS) {
            break;
        }
        const cJSON *thr = cJSON_GetObjectItemCaseSensitive(rw, "thr_coordinates");
        const cJSON *tlat = cJSON_GetArrayItem(thr, 0);
        const cJSON *tlon = cJSON_GetArrayItem(thr, 1);
        if (!cJSON_IsArray(thr) || !cJSON_IsNumber(tlat) || !cJSON_IsNumber(tlon) ||
            !valid_lat_lon(tlat->valuedouble, tlon->valuedouble)) {
            continue;   // 끝 좌표가 없으면 그릴 수 없다
        }
        runway_t *r = &out->runways[out->runway_count++];
        get_str(rw, "designator", r->designator, sizeof(r->designator));
        r->thr_lat = tlat->valuedouble;
        r->thr_lon = tlon->valuedouble;
        if (get_num(rw, "heading", &v)) {
            r->heading_deg = (int16_t)((clamp_long(v, -3600, 3600) % 360 + 360) % 360);
        }
        if (get_num(rw, "length", &v)) {
            r->length_ft = (int32_t)clamp_long(v, 0, 100000);
        }
    }
    cJSON_Delete(root);
    out->valid = ok;
    return ok;
}

// ---- 항공기 ----

static void parse_aircraft(const cJSON *f, aircraft_t *a)
{
    memset(a, 0, sizeof(*a));
    get_str(f, "fr24_id", a->fr24_id, sizeof(a->fr24_id));
    get_str(f, "flight", a->flight, sizeof(a->flight));
    get_str(f, "callsign", a->callsign, sizeof(a->callsign));
    get_str(f, "hex", a->hex, sizeof(a->hex));
    get_str(f, "type", a->type, sizeof(a->type));
    get_str(f, "reg", a->reg, sizeof(a->reg));
    get_str(f, "operating_as", a->operating_as, sizeof(a->operating_as));
    get_str(f, "painted_as", a->painted_as, sizeof(a->painted_as));
    get_str(f, "orig_iata", a->orig_iata, sizeof(a->orig_iata));
    get_str(f, "dest_iata", a->dest_iata, sizeof(a->dest_iata));
    get_str(f, "orig_icao", a->orig_icao, sizeof(a->orig_icao));
    get_str(f, "dest_icao", a->dest_icao, sizeof(a->dest_icao));
    get_str(f, "source", a->source, sizeof(a->source));

    // 스쿽: 사양은 문자열 ("0734") 이지만 숫자로 올 때도 받는다
    const cJSON *sq = cJSON_GetObjectItemCaseSensitive(f, "squawk");
    if (cJSON_IsNumber(sq) && sq->valuedouble >= 0 && sq->valuedouble <= 7777) {
        snprintf(a->squawk, sizeof(a->squawk), "%04d", (int)sq->valuedouble);
    } else {
        get_str(f, "squawk", a->squawk, sizeof(a->squawk));
    }

    double v;
    get_num(f, "lat", &a->lat);
    get_num(f, "lon", &a->lon);
    if (get_num(f, "alt", &v)) {
        a->alt_ft = (int32_t)clamp_long(v, -2000, 100000);
    }
    if (get_num(f, "gspeed", &v)) {
        a->gspeed_kt = (int16_t)clamp_long(v, 0, 5000);
    }
    if (get_num(f, "vspeed", &v)) {
        a->vspeed_fpm = (int16_t)clamp_long(v, -32000, 32000);
    }
    if (get_num(f, "track", &v)) {
        a->track_deg = (int16_t)((clamp_long(v, -3600, 3600) % 360 + 360) % 360);
    }
    fr24_parse_iso8601(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "timestamp")), &a->ts_utc);
    fr24_parse_iso8601(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "eta")), &a->eta_utc);
}

int fr24_parse_positions(const char *json, aircraft_t *items, int max, int *in_response)
{
    if (in_response) {
        *in_response = 0;
    }
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return -1;
    }
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (data && !cJSON_IsArray(data) && !cJSON_IsNull(data)) {
        cJSON_Delete(root);
        return -1;
    }
    int n = 0, seen = 0;
    const cJSON *f;
    const cJSON *list = cJSON_IsArray(data) ? data : NULL;
    cJSON_ArrayForEach(f, list) {
        seen++;
        if (n >= max || !cJSON_IsObject(f)) {
            continue;
        }
        aircraft_t *a = &items[n];
        parse_aircraft(f, a);
        double lat, lon;
        if (!a->fr24_id[0] || !get_num(f, "lat", &lat) || !get_num(f, "lon", &lon) || !valid_lat_lon(lat, lon)) {
            continue;   // 위치나 식별자가 없으면 표시할 수 없다
        }
        n++;
    }
    cJSON_Delete(root);
    if (in_response) {
        *in_response = seen;
    }
    return n;
}

// ---- 사용량 / 오류 ----

bool fr24_parse_usage(const char *json, long *credits, long *requests)
{
    *credits = 0;
    *requests = 0;
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    const cJSON *row;
    const cJSON *list = cJSON_IsArray(data) ? data : NULL;
    cJSON_ArrayForEach(row, list) {
        double v;
        if (get_num(row, "credits", &v) && v > 0) {
            *credits += (long)v;
        }
        if (get_num(row, "request_count", &v) && v > 0) {
            *requests += (long)v;
        }
    }
    cJSON_Delete(root);
    return true;
}

void fr24_parse_error(const char *json, char *out, size_t size)
{
    if (size == 0) {
        return;
    }
    out[0] = '\0';
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (cJSON_IsObject(root)) {
        const char *msg = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "message"));
        const char *det = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "details"));
        char buf[256];
        snprintf(buf, sizeof(buf), "%s%s%s", msg ? msg : "", msg && det ? ": " : "", det ? det : "");
        copy_utf8(out, size, buf);
    }
    cJSON_Delete(root);
}
