// 항공기 추적 표 (ac_track.h): 스냅샷 합치기, 1초 외삽, 항적 링 버퍼, 사라짐 처리.

#include "ac_track.h"

#include <string.h>
#include "geo.h"

#define KT_TO_MPS   0.514444

void ac_track_reset(ac_table_t *t)
{
    memset(t, 0, sizeof(*t));
}

int ac_track_find(const ac_table_t *t, const char *hex)
{
    if (!hex || !hex[0]) {
        return -1;
    }
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        if (t->e[i].used && strcmp(t->e[i].ac.hex, hex) == 0) {
            return i;
        }
    }
    return -1;
}

void ac_track_extrapolate(const aircraft_t *a, double dt_s, double *lat, double *lon)
{
    *lat = a->lat;
    *lon = a->lon;
    if (!a->has_track || a->on_ground || a->gspeed_kt <= 0 || !(dt_s > 0)) {
        return;
    }
    if (dt_s > AC_EXTRAP_MAX_S) {
        dt_s = AC_EXTRAP_MAX_S;
    }
    geo_destination(a->lat, a->lon, a->track_deg, a->gspeed_kt * KT_TO_MPS * dt_s, lat, lon);
}

static void predict_one(ac_entry_t *e, uint32_t now_ms)
{
    double dt = (int32_t)(now_ms - e->base_ms) / 1000.0;
    double lat, lon;
    ac_track_extrapolate(&e->ac, dt, &lat, &lon);
    e->x0 = geo_lon_to_x(lon, 0);
    e->y0 = geo_lat_to_y(lat, 0);
}

void ac_track_predict(ac_table_t *t, uint32_t now_ms)
{
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        if (t->e[i].used) {
            predict_one(&t->e[i], now_ms);
        }
    }
}

static void trail_push(ac_entry_t *e, float x, float y)
{
    if (e->trail_len > 0) {
        const ac_point_t *last = &e->trail[(e->trail_head + AC_TRAIL_MAX - 1) % AC_TRAIL_MAX];
        if (last->x == x && last->y == y) {
            return;   // 위치가 그대로 (같은 데이터를 다시 받음)
        }
    }
    e->trail[e->trail_head] = (ac_point_t){ x, y };
    e->trail_head = (uint8_t)((e->trail_head + 1) % AC_TRAIL_MAX);
    if (e->trail_len < AC_TRAIL_MAX) {
        e->trail_len++;
    }
}

int ac_track_trail(const ac_entry_t *e, ac_point_t *out)
{
    int start = (e->trail_head + AC_TRAIL_MAX - e->trail_len) % AC_TRAIL_MAX;
    for (int i = 0; i < e->trail_len; i++) {
        out[i] = e->trail[(start + i) % AC_TRAIL_MAX];
    }
    return e->trail_len;
}

// 새 항공기 자리: 빈 칸, 없으면 가장 오래 빠져 있던(사라지는 중인) 칸. 이번 스냅샷에 있는 칸은 건드리지 않는다
static ac_entry_t *alloc_entry(ac_table_t *t)
{
    ac_entry_t *victim = NULL;
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        ac_entry_t *e = &t->e[i];
        if (!e->used) {
            return e;
        }
        if (e->missed > 0 && (!victim || e->missed > victim->missed)) {
            victim = e;
        }
    }
    return victim;
}

void ac_track_merge(ac_table_t *t, const aircraft_snapshot_t *snap, uint32_t now_ms)
{
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        if (t->e[i].used && t->e[i].missed < UINT8_MAX) {
            t->e[i].missed++;
        }
    }

    int count = snap ? snap->count : 0;
    if (count > APP_MAX_AIRCRAFT) {
        count = APP_MAX_AIRCRAFT;
    }
    for (int k = 0; k < count; k++) {
        const aircraft_t *a = &snap->items[k];
        int idx = ac_track_find(t, a->hex);
        ac_entry_t *e = idx >= 0 ? &t->e[idx] : alloc_entry(t);
        if (!e) {
            continue;   // 표가 가득 참 (같은 hex 가 여러 번 온 경우 등)
        }
        if (idx < 0) {
            memset(e, 0, sizeof(*e));
            e->used = true;
        }
        e->ac = *a;
        e->missed = 0;

        // 위치의 나이: 응답 시각 - 수신 시각 (모르면 0)
        int32_t age_s = 0;
        if (snap->fetched_at > 0 && a->ts_utc > 0 && snap->fetched_at > a->ts_utc) {
            time_t d = snap->fetched_at - a->ts_utc;
            age_s = d > AC_EXTRAP_MAX_S ? AC_EXTRAP_MAX_S : (int32_t)d;
        }
        e->base_ms = now_ms - (uint32_t)age_s * 1000u;
        trail_push(e, (float)geo_lon_to_x(a->lon, 0), (float)geo_lat_to_y(a->lat, 0));
    }

    for (int i = 0; i < AC_TRACK_MAX; i++) {
        if (t->e[i].used && t->e[i].missed > AC_FADE_POLLS) {
            t->e[i].used = false;
        }
    }
    ac_track_predict(t, now_ms);
}

bool ac_is_emergency(const aircraft_t *a)
{
    if (strcmp(a->squawk, "7500") == 0 || strcmp(a->squawk, "7600") == 0 || strcmp(a->squawk, "7700") == 0) {
        return true;
    }
    return a->emergency[0] && strcmp(a->emergency, "none") != 0;
}
