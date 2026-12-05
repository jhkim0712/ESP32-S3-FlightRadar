// ADS-B 응답 파서 (adsb_parse.h). 순수 C + cJSON. 거리 계산은 map/geo.c.

#include "adsb_parse.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "geo.h"

#define M_PER_NM    1852.0

// ---- 도우미 ----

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
            len--;
        }
    }
    memcpy(out, src, len);
    out[len] = '\0';
}

static const char *str_field(const cJSON *obj, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
}

// 앞뒤 공백을 떼고 복사 (readsb 의 "flight" 는 8자로 공백을 채운다)
static void get_str(const cJSON *obj, const char *key, char *out, size_t size)
{
    const char *s = str_field(obj, key);
    if (!s) {
        out[0] = '\0';
        return;
    }
    while (*s == ' ') {
        s++;
    }
    copy_utf8(out, size, s);
    size_t n = strlen(out);
    while (n > 0 && out[n - 1] == ' ') {
        out[--n] = '\0';
    }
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
    return v < (double)lo ? lo : v > (double)hi ? hi : lround(v);
}

static bool valid_lat_lon(double lat, double lon)
{
    return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

static bool in_bounds(const geo_bounds_t *b, double lat, double lon)
{
    return lat <= b->north && lat >= b->south && lon >= b->west && lon <= b->east;
}

// ---- 항공기 한 대 ----

// 반환: 위치가 있고 식별자가 있으면 true
static bool parse_one(const cJSON *f, aircraft_t *a, time_t now)
{
    memset(a, 0, sizeof(*a));
    const char *hex = str_field(f, "hex");
    if (!hex) {
        return false;
    }
    if (*hex == '~') {
        hex++;   // ICAO 주소가 아닌 TIS-B 등 (readsb 표기)
    }
    size_t i = 0;
    for (; hex[i] && i < sizeof(a->hex) - 1; i++) {
        if (!isxdigit((unsigned char)hex[i])) {
            return false;
        }
        a->hex[i] = (char)tolower((unsigned char)hex[i]);
    }
    a->hex[i] = '\0';
    if (i == 0 || hex[i]) {
        return false;   // 비었거나 6자보다 김
    }
    if (!get_num(f, "lat", &a->lat) || !get_num(f, "lon", &a->lon) || !valid_lat_lon(a->lat, a->lon)) {
        return false;
    }

    get_str(f, "flight", a->callsign, sizeof(a->callsign));
    get_str(f, "r", a->reg, sizeof(a->reg));
    get_str(f, "t", a->type, sizeof(a->type));
    get_str(f, "category", a->category, sizeof(a->category));
    get_str(f, "squawk", a->squawk, sizeof(a->squawk));
    get_str(f, "emergency", a->emergency, sizeof(a->emergency));
    get_str(f, "type", a->source, sizeof(a->source));
    const char *cs = a->callsign;
    if (strlen(cs) >= 4 && isalpha((unsigned char)cs[0]) && isalpha((unsigned char)cs[1]) &&
        isalpha((unsigned char)cs[2]) && isdigit((unsigned char)cs[3])) {
        memcpy(a->operator_icao, cs, 3);
        a->operator_icao[3] = '\0';
    }

    double v;
    const cJSON *alt = cJSON_GetObjectItemCaseSensitive(f, "alt_baro");
    if (cJSON_IsString(alt) && strcmp(alt->valuestring, "ground") == 0) {
        a->on_ground = true;
    } else if (get_num(f, "alt_baro", &v) || get_num(f, "alt_geom", &v)) {
        a->alt_ft = (int32_t)clamp_long(v, -2000, 100000);
    }
    if (get_num(f, "gs", &v)) {
        a->gspeed_kt = (int16_t)clamp_long(v, 0, 5000);
    }
    if (get_num(f, "track", &v) || get_num(f, "true_heading", &v)) {
        a->track_deg = (int16_t)((clamp_long(v, -3600, 3600) % 360 + 360) % 360);
        a->has_track = true;
    }
    if (get_num(f, "baro_rate", &v) || get_num(f, "geom_rate", &v)) {
        a->vspeed_fpm = (int16_t)clamp_long(v, -32000, 32000);
    }
    if (now > 0 && get_num(f, "seen_pos", &v) && v >= 0 && v < 86400) {
        a->ts_utc = now - (time_t)lround(v);
    }
    return true;
}

static bool is_ground_vehicle(const aircraft_t *a)
{
    return a->category[0] == 'C' || strcmp(a->type, "TWR") == 0 || strcmp(a->type, "GND") == 0;
}

// ---- 응답 전체 ----

typedef struct {
    float dist;
    int   idx;
} rank_t;

static int cmp_rank(const void *pa, const void *pb)
{
    float a = ((const rank_t *)pa)->dist, b = ((const rank_t *)pb)->dist;
    return a < b ? -1 : a > b ? 1 : 0;
}

int adsb_parse_aircraft(const char *json, const adsb_filter_t *filter, aircraft_t *items, int max,
                        int *in_range, time_t *now_utc)
{
    if (in_range) {
        *in_range = 0;
    }
    if (now_utc) {
        *now_utc = 0;
    }
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return -1;
    }
    const cJSON *ac = cJSON_GetObjectItemCaseSensitive(root, "ac");
    if (ac && !cJSON_IsArray(ac) && !cJSON_IsNull(ac)) {
        cJSON_Delete(root);
        return -1;
    }
    double now_ms;
    time_t now = get_num(root, "now", &now_ms) && now_ms > 0 ? (time_t)(now_ms / 1000.0) : 0;
    if (now_utc) {
        *now_utc = now;
    }

    rank_t *rank = max > 0 ? malloc(sizeof(rank_t) * (size_t)max) : NULL;
    if (max > 0 && !rank) {
        cJSON_Delete(root);
        return -1;
    }
    aircraft_t cand;
    int n = 0, passed = 0;
    const cJSON *f;
    const cJSON *list = cJSON_IsArray(ac) ? ac : NULL;   // 매크로가 인자를 괄호로 감싸지 않는다
    cJSON_ArrayForEach(f, list) {
        if (!cJSON_IsObject(f) || !parse_one(f, &cand, now)) {
            continue;
        }
        if (filter && filter->skip_ground_vehicles && is_ground_vehicle(&cand)) {
            continue;
        }
        if (filter && filter->bounds && !in_bounds(filter->bounds, cand.lat, cand.lon)) {
            continue;
        }
        passed++;
        if (max <= 0) {
            continue;
        }
        float d = filter ? (float)geo_distance_m(filter->center_lat, filter->center_lon, cand.lat, cand.lon) : 0.0f;
        int slot = -1;
        if (n < max) {
            slot = n++;
        } else {
            // 가득 찼으면 가장 먼 것보다 가까울 때만 바꾼다
            int far = 0;
            for (int i = 1; i < n; i++) {
                if (rank[i].dist > rank[far].dist) {
                    far = i;
                }
            }
            if (d < rank[far].dist) {
                slot = far;
            }
        }
        if (slot >= 0) {
            items[slot] = cand;
            rank[slot] = (rank_t){ .dist = d, .idx = slot };
        }
    }
    cJSON_Delete(root);

    // 가까운 순으로 정렬: 순서만 정한 뒤 제자리 순열 적용 (aircraft_t 복사본은 1개만 씀)
    if (n > 1) {
        qsort(rank, (size_t)n, sizeof(rank_t), cmp_rank);
        // rank[k].idx = 정렬 후 k 번째에 올 원래 위치
        for (int start = 0; start < n; start++) {
            if (rank[start].idx < 0 || rank[start].idx == start) {
                continue;
            }
            aircraft_t tmp = items[start];
            int k = start;
            while (rank[k].idx != start) {
                int src = rank[k].idx;
                items[k] = items[src];
                rank[k].idx = -1;
                k = src;
            }
            items[k] = tmp;
            rank[k].idx = -1;
        }
    }
    free(rank);
    if (in_range) {
        *in_range = passed;
    }
    return n;
}

void adsb_parse_error(const char *json, char *out, size_t size)
{
    if (size == 0) {
        return;
    }
    out[0] = '\0';
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (cJSON_IsObject(root)) {
        const char *msg = str_field(root, "error");
        if (!msg) {
            msg = str_field(root, "msg");
        }
        if (msg) {
            copy_utf8(out, size, msg);
        }
    }
    cJSON_Delete(root);
}

int adsb_radius_nm(double center_lat, double center_lon, const geo_bounds_t *b)
{
    const double corners[4][2] = {
        { b->north, b->west }, { b->north, b->east }, { b->south, b->west }, { b->south, b->east },
    };
    double far = 0;
    for (int i = 0; i < 4; i++) {
        double d = geo_distance_m(center_lat, center_lon, corners[i][0], corners[i][1]);
        if (d > far) {
            far = d;
        }
    }
    return (int)ceil(far / M_PER_NM);
}
