// 항공기 레이어: 지도 위 비행기 아이콘(헤딩 회전, 고도별 색) + 콜사인 라벨 + 항적.
//
// 데이터: 추적 표(ac_track.c, LVGL 힙 = PSRAM)가 폴링 스냅샷을 hex 기준으로 이어 붙인다.
//         표의 칸 i 는 객체 풀의 칸 i 와 짝이라 항공기가 바뀌어도 객체를 새로 만들지 않는다.
// 움직임: 1초 타이머가 track·gspeed 로 위치를 외삽하고(ac_track_predict) 아이콘을 옮긴다.
//         새 스냅샷이 오면 실제 위치로 보정된다. 응답에서 빠진 항공기는 2회 폴링 동안 반투명.
// 항적: 칸마다 최근 위치 20점. 지도 뷰 전체를 덮는 투명 객체의 DRAW_MAIN 에서 선으로 그린다.
//       선이 많으면 그리기가 무거우므로 드래그 중에는 그리지 않는다 (손을 떼면 다시 그림).
// 선택: 지도 탭 위치에서 가장 가까운 아이콘(TAP_RADIUS_PX 안)을 hex 로 기억하고, 링으로 강조하고, 상세 패널에 보낸다.
//       새 스냅샷에서도 hex 로 다시 찾으므로 칸이 바뀌어도 선택이 유지된다.
// 추적 표와 설정은 static 이라 화면을 다시 만들어도(언어 변경 등) 유지된다. 선택은 화면과 함께 풀린다.
// 모든 함수는 LVGL 태스크에서 호출한다.

#include "ui_internal.h"

#include <math.h>
#include <string.h>
#include "ac_track.h"
#include "app_state.h"

#define ICON_PX             24
#define LABEL_MIN_ZOOM      8           // 줌 7 이하에서는 라벨 숨김
#define TICK_MS             1000
#define OFFSCREEN_PX        40          // 화면 밖 이만큼까지는 그린다 (라벨 일부가 보이도록)
#define TRAIL_MIN_SEG_PX    3           // 이보다 짧은 항적 선분은 다음 점과 합친다
#define TRAIL_WIDTH         2
#define FADED_OPA           LV_OPA_40
#define TAP_RADIUS_PX       28          // 손가락 탭 허용 거리 (아이콘 24px)
#define RING_PX             38

typedef struct {
    lv_obj_t *img, *label;
    // 마지막으로 적용한 값 (바뀐 경우에만 LVGL 을 부른다)
    int32_t   rot;              // 0.1도 단위
    uint32_t  color;
    lv_opa_t  opa;
    bool      img_shown, label_shown;
    char      text[12];
} pool_obj_t;

// ---- 화면과 무관하게 유지 ----
static ac_table_t *s_tab;
static int32_t     s_merged_seq;        // 마지막으로 합친 ui_subj_aircraft 값
static bool        s_show_trails = true;
static uint8_t     s_icon_px[ICON_PX * ICON_PX];
static lv_image_dsc_t s_icon;

// ---- 화면 객체 (화면이 삭제되면 NULL) ----
static pool_obj_t *s_pool;
static lv_obj_t   *s_overlay;
static lv_obj_t   *s_ring;              // 선택 강조
static lv_timer_t *s_tick;
static char        s_selected[7];       // 선택한 항공기 hex ("" = 없음)

// ---- 비행기 아이콘 (24x24 A8, 위쪽 = 북쪽) ----

// 오른쪽 절반 윤곽 (코 → 꼬리). 왼쪽은 x = 24 - x 로 대칭
static const float k_half[][2] = {
    { 12.0f,  0.8f }, { 13.3f,  2.6f }, { 13.6f,  8.0f }, { 23.0f, 13.6f }, { 23.0f, 15.6f },
    { 13.6f, 12.8f }, { 13.2f, 18.4f }, { 17.2f, 21.0f }, { 17.2f, 22.6f }, { 12.6f, 21.6f },
    { 12.0f, 23.0f },
};
#define HALF_N  (sizeof(k_half) / sizeof(k_half[0]))
#define POLY_N  (HALF_N * 2 - 2)

static void poly_point(int i, float *x, float *y)
{
    if (i < (int)HALF_N) {
        *x = k_half[i][0];
        *y = k_half[i][1];
    } else {
        int m = (int)POLY_N - i;   // 꼬리 → 코 방향으로 거울
        *x = 24.0f - k_half[m][0];
        *y = k_half[m][1];
    }
}

static bool poly_inside(float px, float py)
{
    bool in = false;
    for (int i = 0, j = POLY_N - 1; i < (int)POLY_N; j = i++) {
        float xi, yi, xj, yj;
        poly_point(i, &xi, &yi);
        poly_point(j, &xj, &yj);
        if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) {
            in = !in;
        }
    }
    return in;
}

// 4x4 슈퍼샘플링으로 가장자리를 부드럽게
static void icon_init(void)
{
    if (s_icon.data) {
        return;
    }
    for (int y = 0; y < ICON_PX; y++) {
        for (int x = 0; x < ICON_PX; x++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    hits += poly_inside(x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4);
                }
            }
            s_icon_px[y * ICON_PX + x] = (uint8_t)(hits * 255 / 16);
        }
    }
    s_icon.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_icon.header.cf = LV_COLOR_FORMAT_A8;
    s_icon.header.w = ICON_PX;
    s_icon.header.h = ICON_PX;
    s_icon.header.stride = ICON_PX;
    s_icon.data_size = sizeof(s_icon_px);
    s_icon.data = s_icon_px;
}

// ---- 객체 풀 ----

static void set_shown(lv_obj_t *obj, bool *state, bool shown)
{
    if (*state != shown) {
        *state = shown;
        if (shown) {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static const char *display_name(const aircraft_t *a)
{
    return a->callsign[0] ? a->callsign : a->reg[0] ? a->reg : a->hex;
}

// 데이터가 바뀌었을 때만: 색, 회전, 투명도, 라벨 글자
static void apply_style(pool_obj_t *o, const ac_entry_t *e)
{
    uint32_t color = lv_color_to_u32(ui_aircraft_color(&e->ac));
    if (o->color != color) {
        o->color = color;
        lv_obj_set_style_image_recolor(o->img, lv_color_hex(color), 0);
    }
    int32_t rot = e->ac.has_track ? e->ac.track_deg * 10 : 0;
    if (o->rot != rot) {
        o->rot = rot;
        lv_image_set_rotation(o->img, rot);
    }
    lv_opa_t opa = e->missed ? FADED_OPA : LV_OPA_COVER;
    if (o->opa != opa) {
        o->opa = opa;
        lv_obj_set_style_opa(o->img, opa, 0);
        lv_obj_set_style_opa(o->label, opa, 0);
    }
    const char *name = display_name(&e->ac);
    if (strcmp(o->text, name) != 0) {
        strlcpy(o->text, name, sizeof(o->text));
        lv_label_set_text(o->label, o->text);
    }
}

static void apply_styles(void)
{
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        if (s_tab->e[i].used) {
            apply_style(&s_pool[i], &s_tab->e[i]);
        }
    }
}

void ui_aircraft_layout(void)
{
    ui_map_proj_t p;
    if (!s_overlay || !s_tab || !ui_map_projection(&p)) {
        return;
    }
    bool labels = p.zoom >= LABEL_MIN_ZOOM;
    int sel = ac_track_find(s_tab, s_selected);
    bool ring = false;
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        pool_obj_t *o = &s_pool[i];
        const ac_entry_t *e = &s_tab->e[i];
        float sx = 0, sy = 0;
        bool shown = e->used;
        if (shown) {
            ui_map_project(&p, e->x0, e->y0, &sx, &sy);
            shown = sx > -OFFSCREEN_PX && sx < p.w + OFFSCREEN_PX && sy > -OFFSCREEN_PX && sy < p.h + OFFSCREEN_PX;
        }
        set_shown(o->img, &o->img_shown, shown);
        set_shown(o->label, &o->label_shown, shown && labels);
        if (!shown) {
            continue;
        }
        int32_t x = (int32_t)lroundf(sx), y = (int32_t)lroundf(sy);
        lv_obj_set_pos(o->img, x - ICON_PX / 2, y - ICON_PX / 2);
        if (labels) {
            lv_obj_set_pos(o->label, x + ICON_PX / 2 + 2, y - 9);
        }
        if (i == sel) {
            lv_obj_set_pos(s_ring, x - RING_PX / 2, y - RING_PX / 2);
            ring = true;
        }
    }
    if (ring) {
        lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    }
}

// ---- 선택 ----

// 선택한 항공기의 지금 데이터를 상세 패널에 보낸다
static void push_detail(void)
{
    if (!s_selected[0]) {
        return;
    }
    int idx = ac_track_find(s_tab, s_selected);
    if (idx >= 0) {
        ui_detail_panel_show(&s_tab->e[idx].ac, s_tab->e[idx].missed > 0);
    } else {
        ui_detail_panel_show(NULL, true);   // 표에서 지워짐: 패널은 마지막 데이터로 남는다
    }
}

void ui_aircraft_select(const char *hex)
{
    strlcpy(s_selected, hex ? hex : "", sizeof(s_selected));
    if (s_selected[0]) {
        push_detail();
    } else {
        ui_detail_panel_hide();
    }
    ui_aircraft_layout();
}

bool ui_aircraft_tap(int32_t x, int32_t y)
{
    if (!s_overlay || !s_tab) {
        return false;
    }
    // 보이는 아이콘 중 가장 가까운 것 (위치는 layout 이 놓은 객체 좌표 그대로)
    int best = -1;
    int32_t best_d2 = TAP_RADIUS_PX * TAP_RADIUS_PX;
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        const pool_obj_t *o = &s_pool[i];
        if (!s_tab->e[i].used || !o->img_shown) {
            continue;
        }
        int32_t dx = lv_obj_get_x(o->img) + ICON_PX / 2 - x, dy = lv_obj_get_y(o->img) + ICON_PX / 2 - y;
        int32_t d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best = i;
            best_d2 = d2;
        }
    }
    if (best < 0) {
        if (s_selected[0]) {
            ui_aircraft_select(NULL);
        }
        return false;
    }
    ui_aircraft_select(s_tab->e[best].ac.hex);
    return true;
}

// ---- 항적 ----

static bool seg_outside(float x1, float y1, float x2, float y2, int32_t w, int32_t h)
{
    return (x1 < 0 && x2 < 0) || (y1 < 0 && y2 < 0) || (x1 > w && x2 > w) || (y1 > h && y2 > h);
}

static void draw_trails(lv_event_t *ev)
{
    ui_map_proj_t p;
    if (!s_show_trails || !s_tab || !ui_map_projection(&p) || p.moving) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(ev);
    lv_area_t a;
    lv_obj_get_coords(s_overlay, &a);
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.width = TRAIL_WIDTH;

    ac_point_t pts[AC_TRAIL_MAX];
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        const ac_entry_t *e = &s_tab->e[i];
        if (!e->used) {
            continue;
        }
        int n = ac_track_trail(e, pts);
        if (n == 0) {
            continue;
        }
        dsc.color = ui_aircraft_color(&e->ac);
        dsc.opa = e->missed ? LV_OPA_20 : LV_OPA_50;
        float px, py;
        ui_map_project(&p, pts[0].x, pts[0].y, &px, &py);
        for (int k = 1; k <= n; k++) {   // 마지막 선분은 지금(외삽) 위치까지
            float qx, qy;
            if (k < n) {
                ui_map_project(&p, pts[k].x, pts[k].y, &qx, &qy);
                if (fabsf(qx - px) + fabsf(qy - py) < TRAIL_MIN_SEG_PX) {
                    continue;
                }
            } else {
                ui_map_project(&p, e->x0, e->y0, &qx, &qy);
            }
            if (!seg_outside(px, py, qx, qy, p.w, p.h)) {
                dsc.p1 = (lv_point_precise_t){ a.x1 + (int32_t)lroundf(px), a.y1 + (int32_t)lroundf(py) };
                dsc.p2 = (lv_point_precise_t){ a.x1 + (int32_t)lroundf(qx), a.y1 + (int32_t)lroundf(qy) };
                lv_draw_line(layer, &dsc);
            }
            px = qx;
            py = qy;
        }
    }
}

void ui_aircraft_set_trails(bool show)
{
    if (s_show_trails != show) {
        s_show_trails = show;
        if (s_overlay) {
            lv_obj_invalidate(s_overlay);
        }
    }
}

// ---- 갱신 ----

static void tick_cb(lv_timer_t *t)
{
    ac_track_predict(s_tab, lv_tick_get());
    ui_aircraft_layout();
    if (s_show_trails) {
        lv_obj_invalidate(s_overlay);   // 항적 끝 선분이 아이콘을 따라가도록
    }
}

static void aircraft_cb(lv_observer_t *o, lv_subject_t *s)
{
    int32_t seq = lv_subject_get_int(s);
    if (seq != s_merged_seq) {   // 화면을 다시 만들 때 같은 스냅샷을 또 합치지 않는다 (외삽 기준 시각이 바뀜)
        s_merged_seq = seq;
        const aircraft_snapshot_t *snap = app_state_aircraft_lock();
        if (snap) {
            ac_track_merge(s_tab, snap, lv_tick_get());
        }
        app_state_aircraft_unlock();
        if (s_tick) {
            lv_timer_reset(s_tick);   // 보정 직후 1초 동안은 그 위치 그대로
        }
    }
    apply_styles();
    ui_aircraft_layout();
    push_detail();
    lv_obj_invalidate(s_overlay);
}

static void on_overlay_deleted(lv_event_t *e)
{
    if (s_tick) {
        lv_timer_delete(s_tick);
        s_tick = NULL;
    }
    lv_free(s_pool);   // 풀의 LVGL 객체는 지도 뷰와 함께 삭제된다
    s_pool = NULL;
    s_overlay = NULL;
    s_ring = NULL;
    s_selected[0] = '\0';
}

// ---- 생성 ----

void ui_aircraft_layer_create(lv_obj_t *parent, int32_t w, int32_t h)
{
    icon_init();
    if (!s_tab) {
        s_tab = lv_malloc(sizeof(ac_table_t));   // 약 45KB, LVGL 힙 = PSRAM
        if (!s_tab) {
            LV_LOG_ERROR("aircraft table alloc failed");
            return;
        }
        ac_track_reset(s_tab);
    }
    s_pool = lv_malloc_zeroed(sizeof(pool_obj_t) * AC_TRACK_MAX);
    if (!s_pool) {
        LV_LOG_ERROR("aircraft pool alloc failed");
        return;
    }

    // 항적 (아이콘 아래)
    s_overlay = lv_obj_create(parent);
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, w, h);
    lv_obj_remove_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_overlay, draw_trails, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_overlay, on_overlay_deleted, LV_EVENT_DELETE, NULL);

    // 객체 풀: 라벨을 먼저 만들어 아이콘이 라벨 위에 오게 한다
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        pool_obj_t *o = &s_pool[i];
        o->label = lv_label_create(parent);
        lv_obj_set_style_text_font(o->label, &lv_font_montserrat_14, 0);   // 콜사인은 ASCII
        lv_obj_set_style_text_color(o->label, UI_COLOR_TEXT, 0);
        lv_label_set_text_static(o->label, "");
        lv_obj_add_flag(o->label, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < AC_TRACK_MAX; i++) {
        pool_obj_t *o = &s_pool[i];
        o->img = lv_image_create(parent);
        lv_image_set_src(o->img, &s_icon);
        lv_image_set_antialias(o->img, true);
        lv_obj_set_style_image_recolor_opa(o->img, LV_OPA_COVER, 0);
        lv_obj_remove_flag(o->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(o->img, LV_OBJ_FLAG_HIDDEN);
        o->rot = -1;
        o->color = UINT32_MAX;
        o->opa = LV_OPA_TRANSP;   // 처음 apply_style 에서 반드시 설정되도록
    }

    // 선택 링 (아이콘 위)
    s_ring = lv_obj_create(parent);
    lv_obj_remove_style_all(s_ring);
    lv_obj_set_size(s_ring, RING_PX, RING_PX);
    lv_obj_set_style_radius(s_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(s_ring, UI_COLOR_TEXT, 0);
    lv_obj_set_style_border_width(s_ring, 2, 0);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);

    s_tick = lv_timer_create(tick_cb, TICK_MS, NULL);
    // 바로 한 번 불림: 새 스냅샷이 있으면 합치고, 객체에 스타일·위치를 적용한다
    lv_subject_add_observer_obj(&ui_subj_aircraft, aircraft_cb, s_overlay, NULL);
}
