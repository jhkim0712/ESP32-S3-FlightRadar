// 공항 표 조회 (airport_db.h). 파일을 한 줄씩 읽어 앞 두 열만 비교하고, 맞는 줄만 해석한다.

#include "airport_db.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COLS 9

static bool valid_lat_lon(double lat, double lon)
{
    return isfinite(lat) && isfinite(lon) && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

// 문자열 전체가 숫자면 true
static bool parse_double(const char *s, double *out)
{
    if (!s || !*s) {
        return false;
    }
    char *end;
    double v = strtod(s, &end);
    if (*end != '\0' || !isfinite(v)) {
        return false;
    }
    *out = v;
    return true;
}

// [p, end) 를 out 에 잘라 복사 (UTF-8 문자 중간에서 자르지 않음)
static void copy_span(char *out, size_t size, const char *p, const char *end)
{
    size_t len = (size_t)(end - p);
    if (len >= size) {
        len = size - 1;
        while (len > 0 && ((unsigned char)p[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(out, p, len);
    out[len] = '\0';
}

// 활주로 끝 하나 추가: ident, lat, lon, heading (문자열 조각)
static void add_end(airport_t *a, const char *ident, const char *lat, const char *lon, const char *hdg, double len)
{
    double la, lo, h;
    if (a->runway_count >= APP_MAX_RUNWAYS || !*ident || !parse_double(lat, &la) || !parse_double(lon, &lo) ||
        !valid_lat_lon(la, lo)) {
        return;   // 끝 좌표가 없으면 그릴 수 없다
    }
    runway_t *r = &a->runways[a->runway_count++];
    memset(r, 0, sizeof(*r));
    copy_span(r->designator, sizeof(r->designator), ident, ident + strlen(ident));
    r->thr_lat = la;
    r->thr_lon = lo;
    r->heading_deg = parse_double(hdg, &h) ? (int16_t)(((long)lround(h) % 360 + 360) % 360) : -1;
    r->length_ft = len > 0 && len < 100000 ? (int32_t)lround(len) : 0;
}

// "le_ident,le_lat,le_lon,le_hdg,he_ident,he_lat,he_lon,he_hdg,length" 하나 (buf 는 수정됨)
static void parse_runway(airport_t *a, char *buf)
{
    char *f[9];
    int n = 0;
    char *p = buf;
    for (;;) {
        f[n++] = p;
        char *c = strchr(p, ',');
        if (!c || n == 9) {
            break;
        }
        *c = '\0';
        p = c + 1;
    }
    if (n != 9 || strchr(f[8], ',')) {
        return;
    }
    double len = 0;
    parse_double(f[8], &len);
    add_end(a, f[0], f[1], f[2], f[3], len);
    add_end(a, f[4], f[5], f[6], f[7], len);
}

bool airport_db_parse_line(const char *line, const char *code, airport_t *out)
{
    if (!line || line[0] == '#' || line[0] == '\0') {
        return false;
    }
    // 열 경계 찾기 (줄을 고치지 않고)
    const char *start[COLS], *end[COLS];
    const char *p = line;
    int n = 0;
    while (n < COLS) {
        start[n] = p;
        const char *t = p + strcspn(p, "\t\r\n");
        end[n] = t;
        n++;
        if (*t != '\t') {
            break;
        }
        p = t + 1;
    }
    if (n < COLS - 1) {
        return false;   // 활주로 열은 없어도 된다
    }
    if (code) {
        size_t cl = strlen(code);
        bool icao = (size_t)(end[0] - start[0]) == cl && memcmp(start[0], code, cl) == 0;
        bool iata = (size_t)(end[1] - start[1]) == cl && memcmp(start[1], code, cl) == 0;
        if (!icao && !iata) {
            return false;
        }
    }

    memset(out, 0, sizeof(*out));
    char num[32];
    copy_span(out->icao, sizeof(out->icao), start[0], end[0]);
    copy_span(out->iata, sizeof(out->iata), start[1], end[1]);
    copy_span(num, sizeof(num), start[2], end[2]);
    bool ok = parse_double(num, &out->lat);
    copy_span(num, sizeof(num), start[3], end[3]);
    ok = ok && parse_double(num, &out->lon) && valid_lat_lon(out->lat, out->lon);
    double elev;
    copy_span(num, sizeof(num), start[4], end[4]);
    if (parse_double(num, &elev) && elev > -2000 && elev < 30000) {
        out->elevation_ft = (int32_t)lround(elev);
    }
    copy_span(out->country_code, sizeof(out->country_code), start[5], end[5]);
    copy_span(out->city, sizeof(out->city), start[6], end[6]);
    copy_span(out->name, sizeof(out->name), start[7], end[7]);
    if (!ok || (!out->icao[0] && !out->iata[0])) {
        return false;
    }

    if (n == COLS && end[8] > start[8]) {
        size_t len = (size_t)(end[8] - start[8]);
        char *rw = malloc(len + 1);
        if (rw) {
            memcpy(rw, start[8], len);
            rw[len] = '\0';
            char *save = NULL;
            for (char *one = strtok_r(rw, ";", &save); one; one = strtok_r(NULL, ";", &save)) {
                parse_runway(out, one);
            }
            free(rw);
        }
    }
    out->valid = true;
    return true;
}

airport_db_result_t airport_db_find(const char *path, const char *code, airport_t *out)
{
    char norm[5];
    size_t len = code ? strlen(code) : 0;
    if (len < 3 || len > 4) {
        return AIRPORT_DB_BAD_CODE;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isalnum((unsigned char)code[i])) {
            return AIRPORT_DB_BAD_CODE;
        }
        norm[i] = (char)toupper((unsigned char)code[i]);
    }
    norm[len] = '\0';

    FILE *f = fopen(path, "r");
    if (!f) {
        return AIRPORT_DB_NO_FILE;
    }
    char *line = malloc(AIRPORT_DB_LINE_MAX);
    if (!line) {
        fclose(f);
        return AIRPORT_DB_NO_FILE;
    }
    airport_db_result_t res = AIRPORT_DB_NOT_FOUND;
    bool partial = false;   // 이전 fgets 가 줄 끝까지 읽지 못함 → 이어지는 조각은 건너뜀
    while (fgets(line, AIRPORT_DB_LINE_MAX, f)) {
        bool whole = strchr(line, '\n') != NULL || feof(f);
        if (!partial && airport_db_parse_line(line, norm, out)) {
            res = AIRPORT_DB_OK;
            break;
        }
        partial = !whole;
    }
    free(line);
    fclose(f);
    return res;
}
