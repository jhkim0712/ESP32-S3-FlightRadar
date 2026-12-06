// 지도 뷰: SD 카드 타일(RGB565 raw) + 격자 + 공항 마커·활주로 + 축척 막대 + 출처 표기.
//
// 좌표: 줌 z 의 "월드 픽셀"(geo.h). 화면 중심의 월드 좌표(s_cx, s_cy)와 줌(s_zoom)만 상태로 갖고,
// 이동·줌이 바뀌면 relayout() 이 타일 이미지 위치와 겹쳐 그리는 요소를 다시 계산한다.
// 타일 픽셀은 tile_cache 가 갖고 있고, 화면에 붙인 타일은 acquire 로 고정했다가 떼어낼 때 release 한다.
// 캐시에 없는 타일은 APP_EVT_REQ_TILES 로 tile_loader 에 요청하고, APP_EVT_TILE_READY 가 오면 붙인다.
// 이동·줌이 끝나고 500ms 뒤 화면 영역(+10%)을 APP_EVT_REQ_VIEW_CHANGED 로 net_worker 에 알린다.
// 항공기 레이어(aircraft_layer.c)는 ui_map_projection() 으로 같은 좌표계를 쓰고, relayout() 때 함께 옮겨진다.
//
// 지도 상태(중심, 줌)는 static 이라 화면을 다시 만들어도(언어 변경 등) 유지된다.
// 모든 함수는 LVGL 태스크에서 호출한다.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "app_state.h"
#include "geo.h"
#include "tile_cache.h"
#include "tile_loader.h"

#define MAX_SLOTS           20          // 화면에 동시에 보이는 타일 (800x432 → 최대 5x3, 480x752 → 3x4)
#define MAX_RUNWAY_LINES    (APP_MAX_RUNWAYS / 2 + 4)
#define VIEW_MARGIN         0.10
#define VIEW_DEBOUNCE_MS    500
#define DOUBLE_TAP_MS       350
#define TAP_SLOP_PX         12
#define SCALE_MAX_PX        120
#define NOTICE_MS           6000

#define COLOR_MAP_BG        lv_color_hex(0x10151C)
#define COLOR_GRID          lv_color_hex(0x2A3340)
#define COLOR_RUNWAY        lv_color_hex(0xC9D1D9)
#define COLOR_AIRPORT       lv_color_hex(0xFFB000)

typedef struct {
    tile_id_t       id;
    bool            assigned;   // 이번 배치에서 이 칸이 맡은 타일이 있음
    const uint8_t  *px;         // acquire 한 픽셀 (NULL = 아직 캐시에 없음 → 격자)
    lv_image_dsc_t  dsc;
    lv_obj_t       *img;
} slot_t;

// ---- 지도 상태 (화면을 다시 만들어도 유지) ----
static int      s_zoom = SETTINGS_ZOOM_DEFAULT;
static double   s_cx, s_cy;              // 화면 중심의 월드 픽셀 좌표 (s_zoom 기준)
static bool     s_centered;              // 공항 위치로 한 번이라도 맞췄는지
static char     s_centered_on[5];        // 마지막으로 중심을 맞춘 공항 (ICAO/IATA)
static bool     s_notice_shown;          // "지도 타일 없음" 은 부팅 후 한 번만

// ---- 화면 객체 (화면이 삭제되면 NULL) ----
static lv_obj_t *s_root;
static int32_t   s_w, s_h;
static slot_t    s_slots[MAX_SLOTS];
static lv_obj_t *s_runways[MAX_RUNWAY_LINES];
static lv_point_precise_t s_runway_pts[MAX_RUNWAY_LINES][2];
static lv_obj_t *s_marker;
static lv_obj_t *s_scale_bar, *s_scale_label;
static lv_obj_t *s_attr;
static lv_obj_t *s_btns;
static int32_t   s_right_inset;          // 상세 패널이 가린 오른쪽 폭
static lv_timer_t *s_view_timer;
static tile_request_t s_last_req;

// 드래그 / 더블 탭
static bool     s_dragging;
static int32_t  s_drag_total;
static uint32_t s_last_tap_ms;
static lv_point_t s_last_tap;

static double world(void)
{
    return geo_world_size(s_zoom);
}

// 위경도 → 화면 좌표 (지도 뷰 기준)
static void to_screen(double lat, double lon, float *x, float *y)
{
    *x = (float)(geo_lon_to_x(lon, s_zoom) - (s_cx - s_w / 2.0));
    *y = (float)(geo_lat_to_y(lat, s_zoom) - (s_cy - s_h / 2.0));
}

static void center_latlon(double *lat, double *lon)
{
    *lon = geo_x_to_lon(s_cx, s_zoom);
    *lat = geo_y_to_lat(s_cy, s_zoom);
}

static void clamp_center(void)
{
    double w = world();
    s_cx = fmod(s_cx, w);
    if (s_cx < 0) {
        s_cx += w;
    }
    double half = s_h / 2.0;
    double lo = half < w / 2 ? half : w / 2, hi = w - lo;
    s_cy = s_cy < lo ? lo : s_cy > hi ? hi : s_cy;
}

static void center_on(double lat, double lon, int zoom)
{
    s_zoom = zoom < SETTINGS_ZOOM_MIN ? SETTINGS_ZOOM_MIN : zoom > SETTINGS_ZOOM_MAX ? SETTINGS_ZOOM_MAX : zoom;
    s_cx = geo_lon_to_x(lon, s_zoom);
    s_cy = geo_lat_to_y(lat, s_zoom);
    clamp_center();
}

// ---- 타일 칸 ----

static void slot_release(slot_t *sl)
{
    if (sl->px) {
        tile_cache_release(sl->id);
        sl->px = NULL;
    }
}

static void slot_attach(slot_t *sl)
{
    sl->px = tile_cache_acquire(sl->id);
    if (!sl->px) {
        lv_obj_add_flag(sl->img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    sl->dsc.data = sl->px;
    lv_image_set_src(sl->img, &sl->dsc);
    lv_obj_remove_flag(sl->img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(sl->img);
}

typedef struct {
    tile_id_t id;
    int32_t   x, y;      // 화면 위치 (왼쪽 위)
    int32_t   d2;        // 화면 중심까지 거리² (가까운 타일부터 요청)
} need_t;

static int cmp_need(const void *a, const void *b)
{
    int32_t da = ((const need_t *)a)->d2, db = ((const need_t *)b)->d2;
    return da < db ? -1 : da > db;
}

// 지금 화면에 필요한 타일 → 칸 배정, 없는 타일은 tile_loader 에 요청
static void layout_tiles(void)
{
    const int n = 1 << s_zoom;
    const double x0 = s_cx - s_w / 2.0, y0 = s_cy - s_h / 2.0;
    const int tx0 = (int)floor(x0 / TILE_PX), tx1 = (int)floor((x0 + s_w - 1) / TILE_PX);
    const int ty0 = (int)floor(y0 / TILE_PX), ty1 = (int)floor((y0 + s_h - 1) / TILE_PX);

    need_t need[MAX_SLOTS];
    int count = 0;
    for (int ty = ty0; ty <= ty1; ty++) {
        if (ty < 0 || ty >= n) {
            continue;
        }
        for (int tx = tx0; tx <= tx1 && count < MAX_SLOTS; tx++) {
            need_t *nd = &need[count++];
            nd->id = (tile_id_t){ .z = (uint8_t)s_zoom, .x = (uint16_t)(((tx % n) + n) % n), .y = (uint16_t)ty };
            nd->x = (int32_t)lround(tx * (double)TILE_PX - x0);
            nd->y = (int32_t)lround(ty * (double)TILE_PX - y0);
            int32_t dx = nd->x + TILE_PX / 2 - s_w / 2, dy = nd->y + TILE_PX / 2 - s_h / 2;
            nd->d2 = dx * dx + dy * dy;
        }
    }
    qsort(need, (size_t)count, sizeof(need[0]), cmp_need);

    // 1) 이미 맡고 있는 타일은 그대로 두고 위치만 옮긴다
    bool done[MAX_SLOTS] = { false };
    for (int i = 0; i < MAX_SLOTS; i++) {
        s_slots[i].assigned = false;
    }
    for (int k = 0; k < count; k++) {
        for (int i = 0; i < MAX_SLOTS; i++) {
            slot_t *sl = &s_slots[i];
            if (!sl->assigned && sl->id.z != 0 && tile_id_eq(sl->id, need[k].id)) {   // z 0 = 빈 칸
                sl->assigned = true;
                done[k] = true;
                lv_obj_set_pos(sl->img, need[k].x, need[k].y);
                if (!sl->px) {
                    slot_attach(sl);   // 그사이 캐시에 들어왔을 수 있다
                }
                break;
            }
        }
    }
    // 2) 나머지는 빈 칸에
    for (int k = 0; k < count; k++) {
        if (done[k]) {
            continue;
        }
        for (int i = 0; i < MAX_SLOTS; i++) {
            slot_t *sl = &s_slots[i];
            if (sl->assigned) {
                continue;
            }
            slot_release(sl);
            sl->id = need[k].id;
            sl->assigned = true;
            lv_obj_set_pos(sl->img, need[k].x, need[k].y);
            slot_attach(sl);
            break;
        }
    }
    // 3) 쓰지 않는 칸은 비운다
    for (int i = 0; i < MAX_SLOTS; i++) {
        slot_t *sl = &s_slots[i];
        if (!sl->assigned) {
            slot_release(sl);
            sl->id = (tile_id_t){ 0 };
            lv_obj_add_flag(sl->img, LV_OBJ_FLAG_HIDDEN);
        }
    }

    // 4) 캐시에 없는 타일 요청 (목록이 바뀐 경우만)
    tile_request_t req = { 0 };
    for (int k = 0; k < count && req.count < TILE_REQ_MAX; k++) {
        req.ids[req.count++] = need[k].id;
    }
    if (memcmp(&req, &s_last_req, sizeof(req)) != 0) {
        s_last_req = req;
        app_event_post(APP_EVT_REQ_TILES, &req, sizeof(req));
    }
}

// ---- 겹쳐 그리는 요소 ----

static void set_line(lv_obj_t *line, lv_point_precise_t pts[2], float x1, float y1, float x2, float y2)
{
    float minx = x1 < x2 ? x1 : x2, miny = y1 < y2 ? y1 : y2;
    lv_obj_set_pos(line, (int32_t)floorf(minx), (int32_t)floorf(miny));
    pts[0].x = x1 - floorf(minx);
    pts[0].y = y1 - floorf(miny);
    pts[1].x = x2 - floorf(minx);
    pts[1].y = y2 - floorf(miny);
    lv_line_set_points(line, pts, 2);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_HIDDEN);
}

static void layout_airport(void)
{
    for (int i = 0; i < MAX_RUNWAY_LINES; i++) {
        lv_obj_add_flag(s_runways[i], LV_OBJ_FLAG_HIDDEN);
    }
    airport_t *a = lv_malloc(sizeof(airport_t));
    if (!a) {
        return;
    }
    app_state_get_airport(a);
    if (!a->valid) {
        lv_obj_add_flag(s_marker, LV_OBJ_FLAG_HIDDEN);
        lv_free(a);
        return;
    }
    float x, y;
    to_screen(a->lat, a->lon, &x, &y);
    lv_obj_set_pos(s_marker, (int32_t)x - lv_obj_get_width(s_marker) / 2, (int32_t)y - lv_obj_get_height(s_marker) / 2);
    lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_HIDDEN);

    // 활주로: 반대편 끝과 짝지어 선으로. 짝이 없으면 방위·길이로 그린다
    bool used[APP_MAX_RUNWAYS] = { false };
    int lines = 0;
    for (int i = 0; i < a->runway_count && lines < MAX_RUNWAY_LINES; i++) {
        if (used[i]) {
            continue;
        }
        const runway_t *r = &a->runways[i];
        double lat2 = 0, lon2 = 0;
        bool ok = false;
        for (int j = i + 1; j < a->runway_count; j++) {
            if (!used[j] && geo_runway_reciprocal(r->designator, a->runways[j].designator)) {
                used[j] = true;
                lat2 = a->runways[j].thr_lat;
                lon2 = a->runways[j].thr_lon;
                ok = true;
                break;
            }
        }
        if (!ok && r->heading_deg >= 0 && r->length_ft > 0) {
            geo_destination(r->thr_lat, r->thr_lon, r->heading_deg, r->length_ft * 0.3048, &lat2, &lon2);
            ok = true;
        }
        if (!ok) {
            continue;
        }
        float x1, y1, x2, y2;
        to_screen(r->thr_lat, r->thr_lon, &x1, &y1);
        to_screen(lat2, lon2, &x2, &y2);
        set_line(s_runways[lines], s_runway_pts[lines], x1, y1, x2, y2);
        lines++;
    }
    lv_free(a);
}

static void layout_scale(void)
{
    double lat, lon;
    center_latlon(&lat, &lon);
    double mpp = geo_m_per_px(lat, s_zoom);
    // 1, 2, 5 x 10^k m 중 SCALE_MAX_PX 안에 들어가는 가장 긴 값
    double max_m = mpp * SCALE_MAX_PX;
    double base = pow(10.0, floor(log10(max_m)));
    double m = base * 5 <= max_m ? base * 5 : base * 2 <= max_m ? base * 2 : base;
    int32_t px = (int32_t)lround(m / mpp);
    lv_obj_set_width(s_scale_bar, px);
    if (m >= 1000) {
        lv_label_set_text_fmt(s_scale_label, "%d km", (int)lround(m / 1000));
    } else {
        lv_label_set_text_fmt(s_scale_label, "%d m", (int)lround(m));
    }
}

static void relayout(void)
{
    if (!s_root) {
        return;
    }
    layout_tiles();
    layout_airport();
    layout_scale();
    ui_aircraft_layout();
    lv_obj_invalidate(s_root);   // 격자(직접 그림)도 다시
}

bool ui_map_projection(ui_map_proj_t *p)
{
    if (!s_root) {
        return false;
    }
    p->zoom = s_zoom;
    p->scale = ldexp(1.0, s_zoom);
    p->cx = s_cx;
    p->cy = s_cy;
    p->world = world();
    p->w = s_w;
    p->h = s_h;
    p->moving = s_dragging;
    return true;
}

void ui_map_project(const ui_map_proj_t *p, double wx0, double wy0, float *sx, float *sy)
{
    double dx = wx0 * p->scale - p->cx;
    if (dx < -p->world / 2) {          // 날짜변경선 건너편이 더 가까우면 그쪽으로
        dx += p->world;
    } else if (dx > p->world / 2) {
        dx -= p->world;
    }
    *sx = (float)(dx + p->w / 2.0);
    *sy = (float)(wy0 * p->scale - p->cy + p->h / 2.0);
}

// 이동·줌이 끝나고 잠시 뒤 한 번: 화면 영역을 net_worker 에 알린다
static void view_timer_cb(lv_timer_t *t)
{
    lv_timer_pause(t);   // 한 번만 (다음 이동 때 view_changed 가 다시 깨운다)
    double lat, lon;
    center_latlon(&lat, &lon);
    geo_bounds_t b = geo_view_bounds(lat, lon, s_zoom, s_w, s_h, VIEW_MARGIN);
    app_event_post(APP_EVT_REQ_VIEW_CHANGED, &b, sizeof(b));
}

static void view_changed(void)
{
    relayout();
    if (s_view_timer) {
        lv_timer_reset(s_view_timer);
        lv_timer_resume(s_view_timer);
    }
}

// 화면 좌표 (sx, sy) 를 고정한 채 줌 변경
static void zoom_at(int dz, int32_t sx, int32_t sy)
{
    int z = s_zoom + dz;
    if (z < SETTINGS_ZOOM_MIN || z > SETTINGS_ZOOM_MAX) {
        return;
    }
    double px = s_cx - s_w / 2.0 + sx, py = s_cy - s_h / 2.0 + sy;
    double f = ldexp(1.0, dz);
    s_zoom = z;
    s_cx = px * f - sx + s_w / 2.0;
    s_cy = py * f - sy + s_h / 2.0;
    clamp_center();
    view_changed();
}

// ---- 격자 (타일이 없을 때 보이는 배경) ----

static double grid_step(int zoom)
{
    static const double steps[] = { 2.0, 1.0, 0.5, 0.25, 0.1, 0.05, 0.025 };   // 줌 6..12
    int i = zoom - SETTINGS_ZOOM_MIN;
    return steps[i < 0 ? 0 : i > 6 ? 6 : i];
}

static void draw_grid(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(s_root, &a);
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = COLOR_GRID;
    dsc.width = 1;

    const double x0 = s_cx - s_w / 2.0, y0 = s_cy - s_h / 2.0;
    const double step = grid_step(s_zoom);
    double lon_w = geo_x_to_lon(x0, s_zoom), lon_e = geo_x_to_lon(x0 + s_w, s_zoom);
    double lat_n = geo_y_to_lat(y0 < 0 ? 0 : y0, s_zoom), lat_s = geo_y_to_lat(y0 + s_h, s_zoom);
    for (double lon = ceil(lon_w / step) * step; lon <= lon_e && lon_e - lon_w < 360; lon += step) {
        float x = (float)(geo_lon_to_x(lon, s_zoom) - x0);
        dsc.p1 = (lv_point_precise_t){ a.x1 + x, a.y1 };
        dsc.p2 = (lv_point_precise_t){ a.x1 + x, a.y2 };
        lv_draw_line(layer, &dsc);
    }
    for (double lat = ceil(lat_s / step) * step; lat <= lat_n; lat += step) {
        float y = (float)(geo_lat_to_y(lat, s_zoom) - y0);
        dsc.p1 = (lv_point_precise_t){ a.x1, a.y1 + y };
        dsc.p2 = (lv_point_precise_t){ a.x2, a.y1 + y };
        lv_draw_line(layer, &dsc);
    }
}

// ---- 입력 ----

static void on_map_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (code == LV_EVENT_PRESSED) {
        s_drag_total = 0;
    } else if (code == LV_EVENT_PRESSING && indev) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        if (v.x || v.y) {
            s_drag_total += LV_ABS(v.x) + LV_ABS(v.y);
            s_dragging = true;
            s_cx -= v.x;
            s_cy -= v.y;
            clamp_center();
            relayout();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        s_dragging = false;
        if (s_drag_total > 0) {
            view_changed();   // 드래그 중 생략한 항적도 다시 그린다
        }
    } else if (code == LV_EVENT_SHORT_CLICKED && indev && s_drag_total < TAP_SLOP_PX) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        lv_area_t a;
        lv_obj_get_coords(s_root, &a);
        p.x -= a.x1;
        p.y -= a.y1;
        uint32_t now = lv_tick_get();
        if (now - s_last_tap_ms < DOUBLE_TAP_MS && LV_ABS(p.x - s_last_tap.x) < 40 && LV_ABS(p.y - s_last_tap.y) < 40) {
            s_last_tap_ms = 0;
            zoom_at(+1, p.x, p.y);   // 더블 탭: 그 지점을 중심으로 확대
        } else if (ui_aircraft_tap(p.x, p.y)) {
            s_last_tap_ms = 0;       // 항공기 선택 (더블 탭으로 이어지지 않음)
        } else {
            s_last_tap_ms = now;     // 빈 곳: 선택 해제, 더블 탭 대기
            s_last_tap = p;
        }
    }
}

static void on_zoom_in(lv_event_t *e)
{
    zoom_at(+1, s_w / 2, s_h / 2);
}

static void on_zoom_out(lv_event_t *e)
{
    zoom_at(-1, s_w / 2, s_h / 2);
}

static void recenter_airport(bool reset_zoom)
{
    airport_t *a = lv_malloc(sizeof(airport_t));
    if (!a) {
        return;
    }
    app_state_get_airport(a);
    if (a->valid) {
        int zoom = s_zoom;
        if (reset_zoom) {
            app_settings_t s;
            zoom = settings_load(&s) == ESP_OK ? s.default_zoom : SETTINGS_ZOOM_DEFAULT;
        }
        center_on(a->lat, a->lon, zoom);
        strlcpy(s_centered_on, a->icao[0] ? a->icao : a->iata, sizeof(s_centered_on));
        s_centered = true;
        view_changed();
    }
    lv_free(a);
}

static void on_home(lv_event_t *e)
{
    recenter_airport(true);
}

// 공항이 바뀌면 그 공항으로 이동 (같은 공항이면 지금 보던 곳 유지)
static void airport_cb(lv_observer_t *o, lv_subject_t *s)
{
    airport_t *a = lv_malloc(sizeof(airport_t));
    if (!a) {
        return;
    }
    app_state_get_airport(a);
    const char *code = a->icao[0] ? a->icao : a->iata;
    bool moved = a->valid && (!s_centered || strcmp(code, s_centered_on) != 0);
    lv_free(a);
    if (moved) {
        recenter_airport(true);
    } else {
        relayout();
    }
}

static void attribution_cb(lv_observer_t *o, lv_subject_t *s)
{
    api_status_t st;
    app_state_get_api_status(&st);
    lv_label_set_text_fmt(s_attr, "%s\n%s", tile_loader_attribution(),
                          st.source == DATA_SOURCE_ADSB_LOL ? "Aircraft: adsb.lol (https://adsb.lol)"
                                                            : "Aircraft: adsb.fi (https://adsb.fi)");
}

static void on_root_deleted(lv_event_t *e)
{
    for (int i = 0; i < MAX_SLOTS; i++) {
        slot_release(&s_slots[i]);
        s_slots[i].img = NULL;
        s_slots[i].id = (tile_id_t){ 0 };
    }
    if (s_view_timer) {
        lv_timer_delete(s_view_timer);
        s_view_timer = NULL;
    }
    memset(&s_last_req, 0, sizeof(s_last_req));
    s_dragging = false;
    s_right_inset = 0;   // 패널은 지도와 함께 삭제된다
    s_root = NULL;
}

void ui_map_set_right_inset(int32_t px)
{
    s_right_inset = px;
    if (!s_root) {
        return;
    }
    lv_obj_align(s_btns, LV_ALIGN_TOP_RIGHT, -UI_GAP - px, UI_GAP);
    lv_obj_align(s_attr, LV_ALIGN_BOTTOM_RIGHT, -4 - px, -4);   // 출처 표기는 패널에 가리지 않게
}

void ui_map_tile_ready(const tile_ready_t *r)
{
    if (!r->found) {
        if (!s_notice_shown) {
            s_notice_shown = true;
            ui_status_notice(TR("No map tiles on SD card", "지도 타일 없음 (SD 카드)"), NOTICE_MS);
        }
        return;
    }
    if (!s_root) {
        return;
    }
    for (int i = 0; i < MAX_SLOTS; i++) {
        slot_t *sl = &s_slots[i];
        if (sl->assigned && !sl->px && tile_id_eq(sl->id, r->id)) {
            slot_attach(sl);
        }
    }
}

// ---- 생성 ----

static lv_obj_t *map_button(lv_obj_t *parent, const char *symbol, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, 56, 56);
    lv_obj_set_style_bg_color(b, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_90, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_label(b, UI_FONT_L, UI_COLOR_TEXT, symbol));
    return b;
}

lv_obj_t *ui_map_create(lv_obj_t *parent, int32_t w, int32_t h)
{
    s_w = w;
    s_h = h;
    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, w, h);
    lv_obj_set_style_bg_color(s_root, COLOR_MAP_BG, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, on_map_event, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(s_root, draw_grid, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_root, on_root_deleted, LV_EVENT_DELETE, NULL);

    for (int i = 0; i < MAX_SLOTS; i++) {
        slot_t *sl = &s_slots[i];
        memset(sl, 0, sizeof(*sl));
        sl->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        sl->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        sl->dsc.header.w = TILE_PX;
        sl->dsc.header.h = TILE_PX;
        sl->dsc.header.stride = TILE_PX * 2;
        sl->dsc.data_size = TILE_BYTES;
        sl->img = lv_image_create(s_root);
        lv_obj_remove_flag(sl->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(sl->img, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < MAX_RUNWAY_LINES; i++) {
        lv_obj_t *l = lv_line_create(s_root);
        lv_obj_set_style_line_color(l, COLOR_RUNWAY, 0);
        lv_obj_set_style_line_width(l, 4, 0);
        lv_obj_set_style_line_rounded(l, false, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        s_runways[i] = l;
    }
    s_marker = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_marker);
    lv_obj_set_size(s_marker, 14, 14);
    lv_obj_set_style_radius(s_marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(s_marker, COLOR_AIRPORT, 0);
    lv_obj_set_style_border_width(s_marker, 3, 0);
    lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_marker, LV_OBJ_FLAG_HIDDEN);

    ui_aircraft_layer_create(s_root, w, h);   // 항적·아이콘·라벨 (버튼·표기 아래)

    // 오른쪽 버튼: [+] [-] [공항으로]
    lv_obj_t *btns = lv_obj_create(s_root);
    s_btns = btns;
    lv_obj_remove_style_all(btns);
    lv_obj_set_size(btns, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btns, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(btns, 10, 0);
    lv_obj_align(btns, LV_ALIGN_TOP_RIGHT, -UI_GAP - s_right_inset, UI_GAP);
    map_button(btns, LV_SYMBOL_PLUS, on_zoom_in);
    map_button(btns, LV_SYMBOL_MINUS, on_zoom_out);
    map_button(btns, LV_SYMBOL_GPS, on_home);

    // 왼쪽 아래 축척 막대
    s_scale_bar = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_scale_bar);
    lv_obj_set_size(s_scale_bar, 100, 4);
    lv_obj_set_style_bg_color(s_scale_bar, UI_COLOR_TEXT, 0);
    lv_obj_set_style_bg_opa(s_scale_bar, LV_OPA_COVER, 0);
    lv_obj_align(s_scale_bar, LV_ALIGN_BOTTOM_LEFT, UI_GAP, -UI_GAP);
    s_scale_label = ui_label(s_root, UI_FONT_S, UI_COLOR_TEXT, "");
    lv_obj_align_to(s_scale_label, s_scale_bar, LV_ALIGN_OUT_TOP_LEFT, 0, -4);

    // 오른쪽 아래 출처 표기 (지도 타일 + 항공기 데이터, 항상 표시)
    s_attr = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_attr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_attr, UI_COLOR_DIM, 0);
    lv_obj_set_style_text_align(s_attr, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_bg_color(s_attr, COLOR_MAP_BG, 0);
    lv_obj_set_style_bg_opa(s_attr, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(s_attr, 4, 0);
    lv_obj_align(s_attr, LV_ALIGN_BOTTOM_RIGHT, -4 - s_right_inset, -4);
    lv_subject_add_observer_obj(&ui_subj_api, attribution_cb, s_attr, NULL);

    s_view_timer = lv_timer_create(view_timer_cb, VIEW_DEBOUNCE_MS, NULL);
    lv_timer_set_repeat_count(s_view_timer, -1);
    lv_timer_pause(s_view_timer);
    lv_timer_set_auto_delete(s_view_timer, false);

    if (!s_centered) {
        center_on(0, 0, s_zoom);   // 공항 정보가 오면 airport_cb 가 옮긴다
    } else {
        clamp_center();
    }
    lv_subject_add_observer_obj(&ui_subj_airport, airport_cb, s_root, NULL);   // 바로 한 번 불림 → relayout
    if (!tile_loader_has_tiles() && !s_notice_shown) {
        s_notice_shown = true;
        ui_status_notice(TR("No map tiles on SD card", "지도 타일 없음 (SD 카드)"), NOTICE_MS);
    }
    return s_root;
}
