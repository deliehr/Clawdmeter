#include "gitlab_page.h"
#include <Arduino.h>
#include <lvgl.h>
#include <string.h>

#include "theme.h"
#include "hal/board_caps.h"

LV_FONT_DECLARE(font_styrene_20);
LV_FONT_DECLARE(font_styrene_16);
LV_FONT_DECLARE(font_styrene_14);
LV_FONT_DECLARE(font_styrene_12);

// The app resends every 5 minutes; two missed resends mean the numbers may
// be old, so the rows dim rather than pass for current.
#define STALE_AFTER_MS   (11UL * 60UL * 1000UL)
#define SPIN_PERIOD_MS   60
#define SPIN_STEP_DEG    12

// GitLab's own status colours, not the palette: they mean the same in every
// theme. The fill is the colour faded into the background.
#define GL_GREEN   0x52B87A
#define GL_BLUE    0x428FDC
#define GL_ORANGE  0xD99530
#define GL_RED     0xEC5941
#define GL_GREY    0x89888D
#define GL_FILL_MIX 70

struct PageGeometry {
    const lv_font_t* title_font;
    const lv_font_t* name_font;
    int margin_x;
    int title_y;
    int rows_y;
    int row_h;
    int name_h;
    int circle_d;
    int connector;
    int ring_w;
    int stroke_w;
    int max_circles;
    int max_rows;
};

struct Row {
    lv_obj_t* name;
    lv_obj_t* strip;
    char      stages[GL_MAX_STAGES + 1];
};

static PageGeometry G;
static lv_obj_t*  meters_scr = nullptr;
static lv_obj_t*  page_scr = nullptr;
static lv_obj_t*  title_lbl = nullptr;
static lv_obj_t*  empty_lbl = nullptr;
static lv_obj_t*  rows_box = nullptr;
static Row        rows[GL_MAX_PROJECTS];
static GitlabData data = { -1, {} };
static uint32_t   received_ms = 0;
static bool       stale = false;
static int        spin_deg = 0;
static lv_timer_t* spin_timer = nullptr;

static PageGeometry compute_geometry(int w, int h, bool round) {
    PageGeometry g = {};
    const int s = w < h ? w : h;
    if (s >= 400)      { g.title_font = &font_styrene_16; g.name_font = &font_styrene_20; g.circle_d = 34; }
    else if (s >= 230) { g.title_font = &font_styrene_14; g.name_font = &font_styrene_16; g.circle_d = 26; }
    else               { g.title_font = &font_styrene_12; g.name_font = &font_styrene_14; g.circle_d = 20; }
    g.connector = g.circle_d / 4;
    g.ring_w    = g.circle_d >= 30 ? 3 : 2;
    g.stroke_w  = g.circle_d >= 30 ? 3 : 2;
    // A round panel's corners are off the glass: keep everything inside
    // the inscribed square-ish band.
    g.margin_x = round ? w * 17 / 100 : w * 6 / 100;
    g.title_y  = round ? h * 9 / 100 : h * 3 / 100;
    g.name_h   = lv_font_get_line_height(g.name_font);
    g.rows_y   = g.title_y + lv_font_get_line_height(g.title_font) + g.circle_d / 2;
    g.row_h    = g.name_h + 4 + g.circle_d + g.circle_d / 2;
    const int bottom = round ? h * 88 / 100 : h - h * 3 / 100;
    g.max_rows = (bottom - g.rows_y) / g.row_h;
    if (g.max_rows > GL_MAX_PROJECTS) g.max_rows = GL_MAX_PROJECTS;
    if (g.max_rows < 1) g.max_rows = 1;
    const int avail = w - 2 * g.margin_x;
    g.max_circles = (avail + g.connector) / (g.circle_d + g.connector);
    if (g.max_circles > GL_MAX_STAGES) g.max_circles = GL_MAX_STAGES;
    return g;
}

static uint32_t stage_color(char code) {
    switch (code) {
    case 's': return GL_GREEN;
    case 'r': return GL_BLUE;
    case 'w':
    case 'p': return GL_ORANGE;
    case 'f': return GL_RED;
    default:  return GL_GREY;
    }
}

static void draw_stroke(lv_layer_t* layer, lv_color_t c, float x1, float y1, float x2, float y2) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = G.stroke_w;
    d.round_start = 1;
    d.round_end = 1;
    d.p1.x = (lv_value_precise_t)x1;
    d.p1.y = (lv_value_precise_t)y1;
    d.p2.x = (lv_value_precise_t)x2;
    d.p2.y = (lv_value_precise_t)y2;
    lv_draw_line(layer, &d);
}

static void draw_dot(lv_layer_t* layer, lv_color_t c, int cx, int cy) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    const int r = (G.stroke_w + 1) / 2;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r };
    lv_draw_rect(layer, &d, &a);
}

static void draw_chevron(lv_layer_t* layer, lv_color_t c, float cx, float cy, float k) {
    draw_stroke(layer, c, cx - k * 0.2f, cy - k * 0.4f, cx + k * 0.2f, cy);
    draw_stroke(layer, c, cx + k * 0.2f, cy, cx - k * 0.2f, cy + k * 0.4f);
}

static void draw_icon(lv_layer_t* layer, char code, lv_color_t c, int cx, int cy) {
    const float k = G.circle_d * 0.5f;
    switch (code) {
    case 's':
        draw_stroke(layer, c, cx - k * 0.42f, cy + k * 0.02f, cx - k * 0.12f, cy + k * 0.32f);
        draw_stroke(layer, c, cx - k * 0.12f, cy + k * 0.32f, cx + k * 0.42f, cy - k * 0.28f);
        break;
    case 'f':
        draw_stroke(layer, c, cx - k * 0.32f, cy - k * 0.32f, cx + k * 0.32f, cy + k * 0.32f);
        draw_stroke(layer, c, cx - k * 0.32f, cy + k * 0.32f, cx + k * 0.32f, cy - k * 0.32f);
        break;
    case 'w':
        draw_stroke(layer, c, cx, cy - k * 0.42f, cx, cy + k * 0.06f);
        draw_dot(layer, c, cx, cy + (int)(k * 0.38f));
        break;
    case 'p':
        draw_stroke(layer, c, cx - k * 0.18f, cy - k * 0.3f, cx - k * 0.18f, cy + k * 0.3f);
        draw_stroke(layer, c, cx + k * 0.18f, cy - k * 0.3f, cx + k * 0.18f, cy + k * 0.3f);
        break;
    case 'c':
        draw_stroke(layer, c, cx - k * 0.32f, cy + k * 0.32f, cx + k * 0.32f, cy - k * 0.32f);
        break;
    case 'k':
        draw_chevron(layer, c, cx - k * 0.2f, cy, k);
        draw_chevron(layer, c, cx + k * 0.2f, cy, k);
        break;
    case 'm':
        draw_chevron(layer, c, cx + k * 0.05f, cy, k);
        break;
    case 'r': {
        lv_draw_arc_dsc_t a;
        lv_draw_arc_dsc_init(&a);
        a.color = c;
        a.width = G.stroke_w;
        a.center.x = cx;
        a.center.y = cy;
        a.radius = (uint16_t)(k * 0.48f);
        a.start_angle = spin_deg;
        a.end_angle = spin_deg + 270;
        a.rounded = 1;
        lv_draw_arc(layer, &a);
        break;
    }
    default:
        break;
    }
}

static void strip_draw_cb(lv_event_t* e) {
    const Row* r = (const Row*)lv_event_get_user_data(e);
    lv_obj_t* obj = lv_event_get_target_obj(e);
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t box;
    lv_obj_get_coords(obj, &box);

    int n = (int)strlen(r->stages);
    if (n > G.max_circles) n = G.max_circles;
    const int d = G.circle_d;
    const int cy = box.y1 + d / 2;
    const lv_color_t bg = THEME_BG;

    for (int i = 0; i + 1 < n; i++) {
        const int x = box.x1 + i * (d + G.connector) + d;
        draw_stroke(layer, lv_color_hex(GL_GREY), x - 1, cy, x + G.connector + 1, cy);
    }

    lv_draw_rect_dsc_t circle;
    lv_draw_rect_dsc_init(&circle);
    circle.radius = LV_RADIUS_CIRCLE;
    circle.bg_opa = LV_OPA_COVER;
    circle.border_width = G.ring_w;
    circle.border_opa = LV_OPA_COVER;
    for (int i = 0; i < n; i++) {
        const lv_color_t c = lv_color_hex(stage_color(r->stages[i]));
        const int x = box.x1 + i * (d + G.connector);
        lv_area_t a = { x, box.y1, x + d - 1, box.y1 + d - 1 };
        circle.bg_color = lv_color_mix(c, bg, GL_FILL_MIX);
        circle.border_color = c;
        lv_draw_rect(layer, &circle, &a);
        draw_icon(layer, r->stages[i], c, x + d / 2, cy);
    }
}

static bool any_running(void) {
    for (int i = 0; i < data.count && i < G.max_rows; i++)
        if (strchr(rows[i].stages, 'r')) return true;
    return false;
}

static void spin_cb(lv_timer_t*) {
    spin_deg = (spin_deg + SPIN_STEP_DEG) % 360;
    for (int i = 0; i < data.count && i < G.max_rows; i++)
        if (strchr(rows[i].stages, 'r')) lv_obj_invalidate(rows[i].strip);
}

static void update_spin_timer(void) {
    const bool want = gitlab_page_visible() && any_running();
    if (want) lv_timer_resume(spin_timer);
    else      lv_timer_pause(spin_timer);
}

static void apply_theme_colors(void) {
    lv_obj_set_style_bg_color(page_scr, THEME_BG, 0);
    lv_obj_set_style_text_color(title_lbl, THEME_DIM, 0);
    lv_obj_set_style_text_color(empty_lbl, THEME_DIM, 0);
    for (int i = 0; i < G.max_rows; i++) lv_obj_set_style_text_color(rows[i].name, THEME_TEXT, 0);
}

static void refresh_rows(void) {
    const int shown = data.count < 0 ? 0 : (data.count < G.max_rows ? data.count : G.max_rows);
    for (int i = 0; i < G.max_rows; i++) {
        Row& r = rows[i];
        if (i < shown) {
            lv_label_set_text(r.name, data.projects[i].name);
            memcpy(r.stages, data.projects[i].stages, sizeof(r.stages));
            lv_obj_clear_flag(r.name, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(r.strip, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(r.strip);
        } else {
            r.stages[0] = '\0';
            lv_obj_add_flag(r.name, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(r.strip, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (shown > 0) {
        lv_obj_add_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(empty_lbl, data.count < 0 ? "Waiting for GitLab..." : "No pipelines");
        lv_obj_clear_flag(empty_lbl, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_opa(rows_box, stale ? LV_OPA_40 : LV_OPA_COVER, 0);
}

static lv_obj_t* bare_obj(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

void gitlab_page_init(void) {
    const BoardCaps& caps = board_caps();
    const int w = caps.width, h = caps.height;
    G = compute_geometry(w, h, caps.round_panel);
    meters_scr = lv_screen_active();

    page_scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(page_scr);
    lv_obj_set_size(page_scr, w, h);
    lv_obj_set_style_bg_opa(page_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(page_scr, LV_OBJ_FLAG_SCROLLABLE);

    title_lbl = lv_label_create(page_scr);
    lv_obj_set_style_text_font(title_lbl, G.title_font, 0);
    lv_label_set_text(title_lbl, "Pipelines");
    lv_obj_align(title_lbl, LV_ALIGN_TOP_MID, 0, G.title_y);

    empty_lbl = lv_label_create(page_scr);
    lv_obj_set_style_text_font(empty_lbl, G.name_font, 0);
    lv_obj_center(empty_lbl);

    rows_box = bare_obj(page_scr);
    lv_obj_set_pos(rows_box, 0, 0);
    lv_obj_set_size(rows_box, w, h);

    const int strip_w = G.max_circles * (G.circle_d + G.connector);
    for (int i = 0; i < G.max_rows; i++) {
        Row& r = rows[i];
        const int y = G.rows_y + i * G.row_h;
        r.name = lv_label_create(rows_box);
        lv_obj_set_style_text_font(r.name, G.name_font, 0);
        lv_label_set_long_mode(r.name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(r.name, w - 2 * G.margin_x);
        lv_obj_set_pos(r.name, G.margin_x, y);

        r.strip = bare_obj(rows_box);
        lv_obj_set_pos(r.strip, G.margin_x, y + G.name_h + 4);
        lv_obj_set_size(r.strip, strip_w, G.circle_d);
        lv_obj_add_event_cb(r.strip, strip_draw_cb, LV_EVENT_DRAW_MAIN, &r);
        r.stages[0] = '\0';
    }

    spin_timer = lv_timer_create(spin_cb, SPIN_PERIOD_MS, nullptr);
    lv_timer_pause(spin_timer);

    apply_theme_colors();
    refresh_rows();
}

void gitlab_page_set_data(const GitlabData* d) {
    data = *d;
    received_ms = millis();
    stale = false;
    if (!page_scr) return;
    refresh_rows();
    update_spin_timer();
}

void gitlab_page_show(void) {
    if (!page_scr || gitlab_page_visible()) return;
    apply_theme_colors();
    refresh_rows();
    // The face lives on the top layer, which every screen shares: hide it
    // with the meters so only this page shows.
    lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    lv_screen_load(page_scr);
    update_spin_timer();
}

void gitlab_page_hide(void) {
    if (!page_scr || !gitlab_page_visible()) return;
    lv_screen_load(meters_scr);
    lv_obj_clear_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    update_spin_timer();
}

bool gitlab_page_visible(void) { return page_scr && lv_screen_active() == page_scr; }

void gitlab_page_tick(void) {
    if (!page_scr || data.count < 0) return;
    const bool now_stale = millis() - received_ms > STALE_AFTER_MS;
    if (now_stale == stale) return;
    stale = now_stale;
    refresh_rows();
}
