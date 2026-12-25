/* SPDX-License-Identifier: GPL-3.0-or-later
 * Data screens built from `openvelo.screen` v1 JSON: a status strip (0-28, hidden: the application's bar replaces it) and a grid of widgets below it.
 * Drawn types: number, text (fixed text), clock, map (route line, one per page), climb (alerts, climb profile or
 * destination). The other types of the format
 * show a placeholder. A file that does not pass the checks is refused and the built-in screen stays. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "datasource.h"
#include "ov_fonts.h"
#include "ov_glyph.h"
#include "ov_ui_priv.h"

#define LOW_BATTERY 0.20
#define PROF_MAX 108            /* profile columns, 2 px each */
#define MAX_WIDGETS 12
#define MAX_COLUMNS 4
#define MAX_ROWS 8
#define MAX_JSON 8192
#define TOP 28   /* the application's status bar (ov_home.c) covers this strip */
#define HEAD 17                 /* height of the caption line of a cell */
#if LV_FONT_MONTSERRAT_12
#define SMALL_FONT lv_font_montserrat_12
#else
#define SMALL_FONT lv_font_montserrat_14   /* the PC preview has no 12 */
#endif

#define MAP_POINTS 600

static const char *const k_default[] = {
    "{\"format\":\"openvelo.screen\",\"version\":1,\"minor\":0,\"id\":\"corsa\",\"name\":\"Corsa\",\"grid\":{\"columns\":4,\"rows\":6},\"widgets\":[{\"id\":\"speed\",\"type\":\"number\",\"x\":0,\"y\":0,\"w\":4,\"h\":2,\"source\":\"speed.current\"},{\"id\":\"climb\",\"type\":\"climb\",\"x\":0,\"y\":2,\"w\":4,\"h\":2},{\"id\":\"distance\",\"type\":\"number\",\"x\":0,\"y\":4,\"w\":2,\"h\":1,\"source\":\"distance.total\"},{\"id\":\"time\",\"type\":\"number\",\"x\":2,\"y\":4,\"w\":2,\"h\":1,\"source\":\"time.moving\"},{\"id\":\"gradient\",\"type\":\"number\",\"x\":0,\"y\":5,\"w\":2,\"h\":1,\"source\":\"gradient.current\"},{\"id\":\"heart\",\"type\":\"number\",\"x\":2,\"y\":5,\"w\":2,\"h\":1,\"source\":\"heart_rate.current\"}]}",
    "{\"format\":\"openvelo.screen\",\"version\":1,\"minor\":0,\"id\":\"sensori\",\"name\":\"Sensori\",\"grid\":{\"columns\":4,\"rows\":6},\"widgets\":[{\"id\":\"heart\",\"type\":\"number\",\"x\":0,\"y\":0,\"w\":2,\"h\":2,\"source\":\"heart_rate.current\"},{\"id\":\"cadence\",\"type\":\"number\",\"x\":2,\"y\":0,\"w\":2,\"h\":2,\"source\":\"cadence.current\"},{\"id\":\"power\",\"type\":\"number\",\"x\":0,\"y\":2,\"w\":4,\"h\":2,\"source\":\"power.current\"},{\"id\":\"temp\",\"type\":\"number\",\"x\":0,\"y\":4,\"w\":2,\"h\":1,\"source\":\"temperature.current\"},{\"id\":\"vam\",\"type\":\"number\",\"x\":2,\"y\":4,\"w\":2,\"h\":1,\"source\":\"ascent.rate\"},{\"id\":\"ascent\",\"type\":\"number\",\"x\":0,\"y\":5,\"w\":2,\"h\":1,\"source\":\"ascent.total\"},{\"id\":\"battery\",\"type\":\"number\",\"x\":2,\"y\":5,\"w\":2,\"h\":1,\"source\":\"battery.level\"}]}",
    "{\"format\":\"openvelo.screen\",\"version\":1,\"minor\":0,\"id\":\"mappa\",\"name\":\"Mappa\",\"grid\":{\"columns\":4,\"rows\":6},\"widgets\":[{\"id\":\"map\",\"type\":\"map\",\"x\":0,\"y\":0,\"w\":4,\"h\":6}]}",
};
#define DEFAULTS ((int)(sizeof k_default / sizeof *k_default))

typedef enum { W_NUMBER, W_TEXT, W_CLIMB, W_CLOCK, W_MAP, W_OTHER } kind_t;
typedef struct {
    kind_t kind;
    uint8_t x, y, w, h;
    ds_id_t src;
    char label[25];
    /* objects */
    lv_obj_t *value, *unit_label, *avg, *max;
    lv_obj_t *card, *icon, *title, *text, *extra, *prof;
    const lv_font_t *fonts[6];
    int was_alert, prof_climb, prof_n, prof_done;
    int32_t ele[PROF_MAX + 1];
    double climb_len;
    lv_obj_t *line, *marker, *zoom_label;
    int map_w, map_h;
} widget_t;

typedef struct {
    char name[25];
    uint8_t columns, rows, count;
    widget_t widget[MAX_WIDGETS];
    lv_obj_t *clock, *gps, *theme_icon, *theme_auto, *batt_icon, *batt, *pause;
    int was_fix, was_low;
} page_t;
/* Pages and map buffers come from the heap: each is above the size from which the device allocates in PSRAM
 * (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), so they should not take internal RAM. */
static page_t *s_page[OV_MAX_PAGES];

/* route line of the map widget: one map per page and one page on screen, so one buffer is enough */
typedef struct { int32_t lat[MAP_POINTS], lon[MAP_POINTS]; lv_point_precise_t line[MAP_POINTS]; } map_buf_t;
static map_buf_t *s_map;
static uint32_t s_map_n;
static bool s_gps_band = true;                    /* off where the app has its own "GPS perso" strip */
static int s_zoom;                                /* 0 = whole route, else follow the position */
static const int k_zoom[] = { 1, 3, 8 };

/* ---------------------------------------------------------------- loading */
static bool integer(const cJSON *o, const char *key, int lo, int hi, uint8_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > hi || v->valuedouble != floor(v->valuedouble))
        return false;
    *out = (uint8_t)v->valuedouble;
    return true;
}

static const char *string(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static bool parse(const cJSON *doc, page_t *p)
{
    uint8_t version;
    const cJSON *grid = cJSON_GetObjectItemCaseSensitive(doc, "grid");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "widgets"), *e;
    if (strcmp(string(doc, "format"), "openvelo.screen") || !integer(doc, "version", 1, 1, &version)
        || !integer(grid, "columns", 1, MAX_COLUMNS, &p->columns) || !integer(grid, "rows", 1, MAX_ROWS, &p->rows)
        || !cJSON_IsArray(list) || cJSON_GetArraySize(list) < 1 || cJSON_GetArraySize(list) > MAX_WIDGETS)
        return false;
    uint32_t used = 0;                                  /* one bit per cell, 4 x 8 */
    int maps = 0;
    snprintf(p->name, sizeof p->name, "%s", string(doc, "name"));
    cJSON_ArrayForEach(e, list) {
        widget_t *w = &p->widget[p->count++];
        if (!integer(e, "x", 0, p->columns - 1, &w->x) || !integer(e, "y", 0, p->rows - 1, &w->y)
            || !integer(e, "w", 1, p->columns - w->x, &w->w) || !integer(e, "h", 1, p->rows - w->y, &w->h))
            return false;
        for (int y = w->y; y < w->y + w->h; y++)
            for (int x = w->x; x < w->x + w->w; x++) {
                uint32_t bit = 1u << (y * MAX_COLUMNS + x);
                if (used & bit) return false;
                used |= bit;
            }
        const char *type = string(e, "type");
        w->kind = !strcmp(type, "number") ? W_NUMBER : !strcmp(type, "text") ? W_TEXT
                : !strcmp(type, "climb") ? W_CLIMB : !strcmp(type, "clock") ? W_CLOCK : !strcmp(type, "map") ? W_MAP : W_OTHER;
        if (w->kind == W_MAP && maps++) return false;
        snprintf(w->label, sizeof w->label, "%s", string(e, *string(e, "label") ? "label" : "text"));
        if (w->kind == W_NUMBER) {
            int id = ds_find(string(e, "source"));
            if (id < 0 || ds_info((ds_id_t)id)->type != DS_TYPE_NUMBER) return false;
            w->src = (ds_id_t)id;
        }
    }
    return true;
}

bool ov_ui_set_screen(int index, const char *json, size_t length)
{
    if (index < 0 || index >= OV_MAX_PAGES || !json || length > MAX_JSON) return false;
    page_t *candidate = calloc(1, sizeof *candidate);
    cJSON *doc = candidate ? cJSON_ParseWithLength(json, length) : NULL;
    bool ok = doc && parse(doc, candidate);
    cJSON_Delete(doc);
    if (!ok) { free(candidate); return false; }
    free(s_page[index]);                    /* a page on screen must be rebuilt: ov_ui_reload */
    s_page[index] = candidate;
    return true;
}

void ov_ui_clear_screens(void)
{
    for (int i = 0; i < OV_MAX_PAGES; i++) { free(s_page[i]); s_page[i] = NULL; }
}

int ov_screen_count(void)
{
    if (!s_page[0])
        for (int i = 0; i < DEFAULTS; i++)
            if (!s_page[i]) ov_ui_set_screen(i, k_default[i], strlen(k_default[i]));
    int n = 0;
    while (n < OV_MAX_PAGES && s_page[n]) n++;
    return n;
}

const char *ov_screen_name(int index) { return *s_page[index]->name ? s_page[index]->name : "Pagina"; }

/* ---------------------------------------------------------------- how a source is shown */
typedef struct { ds_id_t src; const char *name, *unit; } name_t;
static const name_t k_names[] = {
    { DS_SPEED_CURRENT, "Velocità", "km/h" }, { DS_SPEED_AVERAGE, "Velocità media", "km/h" },
    { DS_SPEED_MAX, "Velocità max", "km/h" }, { DS_DISTANCE_TOTAL, "Distanza", "km" },
    { DS_TIME_ELAPSED, "Durata", "" }, { DS_TIME_MOVING, "Tempo", "" }, { DS_ALTITUDE_CURRENT, "Quota", "m" },
    { DS_ASCENT_TOTAL, "Dislivello", "m" }, { DS_ASCENT_RATE, "VAM", "m/h" }, { DS_GRADIENT_CURRENT, "Pendenza", "%" },
    { DS_HEART_RATE_CURRENT, "FC", "bpm" }, { DS_CADENCE_CURRENT, "Cadenza", "rpm" }, { DS_POWER_CURRENT, "Potenza", "W" },
    { DS_TEMPERATURE, "Temp.", "\xC2\xB0""C" }, { DS_BATTERY_LEVEL, "Batteria", "%" },
    { DS_NAV_DEST_DISTANCE, "Arrivo", "km" }, { DS_CLIMB_DISTANCE_REM, "Salita", "km" },
    { DS_CLIMB_ASCENT_REM, "Salita", "m" }, { DS_GEAR_REAR, "Pignone", "" }, { DS_GEAR_FRONT, "Corona", "" },
    { DS_SHIFT_BATTERY, "Cambio", "%" },
};

static const name_t *source_info(ds_id_t src)
{
    for (size_t i = 0; i < sizeof k_names / sizeof *k_names; i++)
        if (k_names[i].src == src) return &k_names[i];
    return NULL;
}

static const char *source_name(ds_id_t src) { return source_info(src) ? source_info(src)->name : ds_info(src)->id; }
/* metric to the unit on screen: "km", "km/h", "m", "m/h"; others unchanged */
static const char *unit_of(const char *unit)
{
    if (!ov_ui_imperial()) return unit;
    return !strcmp(unit, "km") ? "mi" : !strcmp(unit, "km/h") ? "mph" : !strcmp(unit, "m") ? "ft" : !strcmp(unit, "m/h") ? "ft/h" : unit;
}
static double km_of(double km) { return ov_ui_imperial() ? km * 0.621371 : km; }   /* also km/h to mph */
static int m_of(double m) { return (int)((ov_ui_imperial() ? m * 3.28084 : m) + 0.5); }

static const char *source_unit(ds_id_t src) { return source_info(src) ? unit_of(source_info(src)->unit) : ""; }

static bool number(ds_id_t id, double *out)
{
    ds_sample_t s;
    ds_read(id, &s);
    if (s.state != DS_VALID) return false;
    *out = s.value.number;
    return true;
}

static void format(ds_id_t src, char *t, size_t n)
{
    double v;
    if (!number(src, &v)) { snprintf(t, n, "--"); return; }
    const ds_info_t *info = ds_info(src);
    const char *q = info->quantity;
    int decimals = info->decimals;
    if (!strcmp(q, "duration")) {
        unsigned s = (unsigned)v;
        if (s < 3600) snprintf(t, n, "%u:%02u", s / 60, s % 60);
        else snprintf(t, n, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
        return;
    }
    if (!strcmp(q, "speed")) v *= 3.6;
    else if (!strcmp(q, "distance")) v /= 1000;
    else if (!strcmp(q, "ratio")) v *= 100;
    else if (!strcmp(q, "frequency")) v *= 60;
    else if (!strcmp(q, "vertical_speed")) v *= 3600;
    else if (!strcmp(q, "temperature")) v -= 273.15;
    const char *u = source_info(src) ? source_info(src)->unit : "";
    if (!strcmp(u, "km") || !strcmp(u, "km/h")) v = km_of(v);
    else if ((!strcmp(u, "m") || !strcmp(u, "m/h")) && ov_ui_imperial()) v *= 3.28084;
    if (fabs(v) < 0.05) v = 0;                           /* no "-0.0" */
    snprintf(t, n, "%.*f", decimals, v);
}

/* ---------------------------------------------------------------- building */
/* swaps one shared style for another */
static void recolor(lv_obj_t *o, lv_style_t *to)
{
    lv_style_t *const roles[] = { &ov_st.text, &ov_st.muted, &ov_st.nav, &ov_st.warn, &ov_st.on_accent };
    for (size_t i = 0; i < sizeof roles / sizeof *roles; i++)
        if (roles[i] != to) lv_obj_remove_style(o, roles[i], 0);
    lv_obj_remove_style(o, to, 0);
    lv_obj_add_style(o, to, 0);
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

/* A value in the first font of the widget's list that fits the cell with the unit beside it. */
static void num_set(const widget_t *w, lv_obj_t *l, const char *text)
{
    if (!strcmp(lv_label_get_text(l), text)) return;
    lv_obj_t *row = lv_obj_get_parent(l);
    const lv_font_t *small = ov_ui_font(&SMALL_FONT), *font = w->fonts[0];
    lv_point_t u = { 0, 0 };
    if (w->unit_label) lv_text_get_size(&u, lv_label_get_text(w->unit_label), small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int room = lv_obj_get_style_width(row, 0) - (u.x ? u.x + 3 : 0) - 8;
    for (int i = 0; w->fonts[i]; i++) {
        lv_point_t size;
        font = w->fonts[i];
        lv_text_get_size(&size, strlen(text) < 3 ? "888" : text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x <= room) break;
    }
    lv_obj_set_style_text_font(l, font, 0);
    if (w->unit_label) lv_obj_set_style_translate_y(w->unit_label, small->base_line - font->base_line, 0);   /* same baseline */
    lv_label_set_text(l, text);
}

/* the fonts whose digits are not taller than `room`, largest first */
static void fonts_for(widget_t *w, int room)
{
    static const lv_font_t *const all[] = { &ov_font_num_112, &ov_font_num_72, &ov_font_num_54, &ov_font_num_36,
                                            &ov_font_num_28, &ov_font_num_22 };
    const size_t count = sizeof all / sizeof *all;
    int n = 0;
    for (size_t i = 0; i < count; i++) {
        if (all[i]->line_height <= room || i == count - 1) w->fonts[n++] = all[i];
        if (n == 5) break;
    }
    w->fonts[n] = NULL;
}

static lv_obj_t *cell(lv_obj_t *scr, int x, int y, int w, int h)
{
    lv_obj_t *c = ov_box(scr, x, y, w, h);
    lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return c;
}

static lv_obj_t *caption(lv_obj_t *parent, int width, lv_text_align_t align, const char *text)
{
    lv_obj_t *l = ov_label(parent, ov_ui_font(&SMALL_FONT), &ov_st.muted, text);
    lv_obj_set_pos(l, 6, 3);
    lv_obj_set_width(l, width - 12);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_height(l, 16);
    lv_obj_set_style_text_align(l, align, 0);
    return l;
}

/* caption on top, then value and unit side by side, centred in the rest of the cell (as datapage.c) */
static void value_cell(widget_t *w, lv_obj_t *c, int cw, int ch, const char *unit)
{
    fonts_for(w, ch - HEAD - 4);
    lv_obj_t *row = ov_box(c, 0, HEAD, cw, ch - HEAD);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 2, 0);
    w->value = ov_label(row, &ov_font_num_22, &ov_st.text, "");
    w->unit_label = *unit ? ov_label(row, ov_ui_font(&SMALL_FONT), &ov_st.muted, unit) : NULL;
}

static void show(lv_obj_t *o, bool on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* climb elevation, one column per sample, coloured by gradient; the part already ridden is faded */
static void prof_draw_cb(lv_event_t *e)
{
    const widget_t *w = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int32_t lo = w->ele[0], hi = w->ele[0];
    for (int i = 1; i <= w->prof_n; i++) {
        if (w->ele[i] < lo) lo = w->ele[i];
        if (w->ele[i] > hi) hi = w->ele[i];
    }
    double span = hi > lo ? hi - lo : 1;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    for (int i = 0; i < w->prof_n; i++) {
        int i0 = i < 3 ? 0 : i - 3, i1 = i + 3 > w->prof_n ? w->prof_n : i + 3;
        double g = (w->ele[i1] - w->ele[i0]) / (w->climb_len * (i1 - i0) / w->prof_n);
        int h = 5 + (int)((w->ele[i] - lo) / span * (lv_area_get_height(&a) - 6));
        dsc.bg_color = lv_color_hex(ov_palette()->grade[ov_grade_band(g)]);
        dsc.bg_opa = i < w->prof_done ? LV_OPA_30 : LV_OPA_COVER;
        lv_area_t col = { a.x1 + 2 * i, a.y2 - h + 1, a.x1 + 2 * i + 1, a.y2 };
        lv_draw_rect(lv_event_get_layer(e), &dsc, &col);
    }
}

/* ---------------------------------------------------------------- the climb profile object (a cell of the climb page)
 * header (category chip and "Salita 1 di 2"), the elevation drawn in colour by gradient, and a foot with length and top.
 * Small cells lose the header or the foot. Without a route or climbs it says so. */
#define STRETCH 8   /* samples per coloured stretch (16 px) */
#define PROF_TAG_R 5   /* corners of the category chip and of the gradient bubble */
typedef struct {
    lv_obj_t *body, *msg, *chip, *head, *graph, *foot_len, *foot_top;
    int climb, n, done;                 /* climb drawn (-1 none, -2 the whole route), columns, columns already ridden */
    uint32_t gen;                       /* of the route in `ele` */
    int32_t ele[PROF_MAX + 1];
    double len;                         /* the length drawn, cm */
    bool summary, have_grade, with_head;
    double grade;                       /* gradient of the next 100 m, % */
    char head_text[48];                 /* the whole caption: the label may hold it cut with dots */
} cprof_t;

static double cprof_grade(const cprof_t *p, int i0, int i1)
{
    return (p->ele[i1] - p->ele[i0]) / (p->len * (i1 - i0) / p->n);
}

/* the dot at either end of the profile goes past the columns */
static void prof_ext_cb(lv_event_t *e) { lv_event_set_ext_draw_size(e, 6); }

/* the line on top of the `n` columns and the rider at column `done`; returns the y of the dot */
static int prof_line_draw(lv_layer_t *layer, const lv_area_t *a, const int32_t *ele, int n, int done, int32_t lo, double span, int room)
{
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(ov_palette()->text);
    for (int i = 0; i < n; i++) {
        int h = 6 + (int)((ele[i] - lo) / span * room);
        int next = 6 + (int)((ele[i + 1] - lo) / span * room);
        lv_area_t seg = { a->x1 + 2 * i, a->y2 - (h > next ? h : next) + 1, a->x1 + 2 * i + 1, a->y2 - (h < next ? h : next) + 2 };
        lv_draw_rect(layer, &dsc, &seg);
    }
    int x = a->x1 + 2 * done, y = a->y2 - 6 - (int)((ele[done] - lo) / span * room);
    lv_area_t line = { x, y, x + 1, a->y2 };
    lv_draw_rect(layer, &dsc, &line);
    dsc.radius = LV_RADIUS_CIRCLE;
    lv_area_t dot = { x - 4, y - 4, x + 5, y + 5 };
    lv_draw_rect(layer, &dsc, &dot);
    return y;
}

/* columns coloured by the average gradient of their stretch (the part already ridden faded), a line on top, the
 * position marked on it with the current gradient in a bubble */
static void cprof_draw_cb(lv_event_t *e)
{
    const cprof_t *p = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    if (p->n < 2) return;
    int32_t lo = p->ele[0], hi = p->ele[0];
    for (int i = 1; i <= p->n; i++) {
        if (p->ele[i] < lo) lo = p->ele[i];
        if (p->ele[i] > hi) hi = p->ele[i];
    }
    double span = hi > lo ? hi - lo : 1;
    int room = lv_area_get_height(&a) - 14;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    for (int i = 0; i < p->n; i++) {
        int s0 = i / STRETCH * STRETCH, s1 = s0 + STRETCH > p->n ? p->n : s0 + STRETCH;
        int h = 6 + (int)((p->ele[i] - lo) / span * room);
        dsc.bg_color = lv_color_hex(ov_palette()->grade[ov_grade_band(cprof_grade(p, s0, s1))]);
        dsc.bg_opa = i < p->done ? LV_OPA_30 : LV_OPA_COVER;
        lv_area_t col = { a.x1 + 2 * i, a.y2 - h + 1, a.x1 + 2 * i + 1, a.y2 };
        lv_draw_rect(layer, &dsc, &col);
    }
    int x = a.x1 + 2 * p->done, y = prof_line_draw(layer, &a, p->ele, p->n, p->done, lo, span, room);
    if (p->summary || !p->have_grade || lv_area_get_height(&a) < 70) return;
    char txt[16];
    snprintf(txt, sizeof txt, "%.1f%%", p->grade);
    lv_draw_label_dsc_t ld;
    lv_draw_label_dsc_init(&ld);
    ld.font = ov_ui_font(&lv_font_montserrat_14);
    ld.color = lv_color_hex(ov_palette()->text);
    ld.text = txt;
    lv_point_t sz;
    lv_text_get_size(&sz, txt, ld.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int bw = sz.x + 12, bx = x - bw / 2;
    if (bx < a.x1) bx = a.x1;
    if (bx + bw > a.x2) bx = a.x2 - bw;
    lv_draw_rect_dsc_t bd;
    lv_draw_rect_dsc_init(&bd);
    bd.bg_color = lv_color_hex(ov_palette()->bg);
    bd.border_color = lv_color_hex(ov_palette()->text);
    bd.border_width = 1;
    bd.radius = PROF_TAG_R;
    int by = y - 26;   /* above the dot; no room (the peak is near): beside it, on its left */
    if (by < a.y1 - 4) { by = y - 9; bx = x - bw - 8 < a.x1 ? a.x1 : x - bw - 8; }
    lv_area_t box = { bx, by, bx + bw - 1, by + 18 };
    lv_draw_rect(layer, &bd, &box);
    lv_area_t tx = { bx + 6, by + 1, bx + bw - 1, by + 18 };
    lv_draw_label(layer, &ld, &tx);
}

/* chip and caption side by side, centred as one group on the caption line; a caption too long ends with dots */
static void cprof_head_place(const cprof_t *p, bool chip)
{
    const lv_font_t *font = ov_ui_font(&SMALL_FONT);
    int room = lv_obj_get_style_width(p->body, 0) - 12, chip_w = 0;
    lv_point_t sz;
    if (chip) {
        lv_text_get_size(&sz, lv_label_get_text(p->chip), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        chip_w = sz.x + 12;   /* 5 of padding and 1 of border on each side */
        lv_color_t edge = lv_color_hex(ov_palette()->text);   /* follows the theme */
        if (!lv_color_eq(lv_obj_get_style_border_color(p->chip, 0), edge)) lv_obj_set_style_border_color(p->chip, edge, 0);
    }
    int gap = chip ? 6 : 0;
    lv_text_get_size(&sz, p->head_text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int text_w = sz.x > room - chip_w - gap ? room - chip_w - gap : sz.x;
    int x = 6 + (room - chip_w - gap - text_w) / 2;
    if (chip) lv_obj_set_pos(p->chip, x, 2);
    lv_obj_set_pos(p->head, x + chip_w + gap, 4);
    lv_obj_set_width(p->head, text_w);
}

static void cprof_head_set(cprof_t *p, const char *text, bool chip)
{
    if (strcmp(p->head_text, text)) {
        snprintf(p->head_text, sizeof p->head_text, "%s", text);
        lv_label_set_text(p->head, text);
    }
    cprof_head_place(p, chip);
}

static void cprof_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

lv_obj_t *ov_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = ov_box(parent, x, y, w, h);
    cprof_t *p = calloc(1, sizeof *p);
    if (!p) return o;
    lv_obj_set_user_data(o, p);
    lv_obj_add_event_cb(o, cprof_free_cb, LV_EVENT_DELETE, p);
    p->climb = -1;
    p->with_head = h >= 90;
    bool foot = h >= 60;
    int top = p->with_head ? OV_CLIMBPROF_HEAD : 0, bottom = foot ? 18 : 0;
    p->n = (w - 4) / 2 > PROF_MAX ? PROF_MAX : (w - 4) / 2;
    if (p->n < 4) p->n = 4;
    p->body = ov_box(o, 0, 0, w, h);
    p->msg = ov_label(o, ov_ui_font(&lv_font_montserrat_20), &ov_st.text, "");
    lv_obj_set_width(p->msg, w - 8);
    lv_obj_set_style_text_align(p->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(p->msg, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
    if (p->with_head) {
        p->chip = ov_label(p->body, ov_ui_font(&SMALL_FONT), &ov_st.text, "");
        lv_obj_set_style_border_width(p->chip, 1, 0);   /* no fill: colour is only for the gradient */
        lv_obj_set_style_radius(p->chip, PROF_TAG_R, 0);
        lv_obj_set_style_pad_hor(p->chip, 5, 0);
        lv_obj_set_style_pad_ver(p->chip, 1, 0);
        p->head = ov_label(p->body, ov_ui_font(&SMALL_FONT), &ov_st.muted, "");
        lv_label_set_long_mode(p->head, LV_LABEL_LONG_DOT);
        lv_obj_set_height(p->head, lv_font_get_line_height(ov_ui_font(&SMALL_FONT)));
    }
    p->graph = ov_box(p->body, (w - 2 * p->n) / 2, top, 2 * p->n, h - top - bottom);
    lv_obj_add_event_cb(p->graph, cprof_draw_cb, LV_EVENT_DRAW_MAIN, p);
    lv_obj_add_event_cb(p->graph, prof_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(p->graph);
    if (foot) {
        p->foot_len = ov_label(p->body, ov_ui_font(&SMALL_FONT), &ov_st.muted, "");
        lv_obj_set_pos(p->foot_len, 6, h - 16);
        p->foot_top = ov_label(p->body, ov_ui_font(&SMALL_FONT), &ov_st.muted, "");
        lv_obj_align(p->foot_top, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
    }
    return o;
}

/* samples of the profile from the route between two distances */
static void cprof_load(cprof_t *p, const ov_track_t *route, uint32_t from, uint32_t len)
{
    for (int i = 0; i <= p->n; i++) {
        ov_point_t q;
        bool ok = route->at(route->ctx, from + (uint32_t)((uint64_t)len * i / p->n), &q);
        p->ele[i] = ok && q.elevation_cm != OV_ELE_UNKNOWN ? q.elevation_cm : i ? p->ele[i - 1] : 0;
    }
    p->len = len ? len : 1;
}

void ov_climbprof_update(lv_obj_t *o, const ov_track_t *route, uint32_t gen, uint32_t progress, const char *why)
{
    cprof_t *p = lv_obj_get_user_data(o);
    if (!p) return;
    if (gen != p->gen) p->climb = -1;   /* another route: a climb with the same number is not the same climb */
    p->gen = gen;
    ovr_climb_t c = { 0 };
    int climb = -1;
    if (route)
        for (uint32_t i = 0; i < route->climb_count && climb < 0; i++)
            if (route->climb(route->ctx, i, &c) && c.end_distance_cm > progress) climb = (int)i;
    bool summary = climb < 0 && route && route->climb_count;
    if (!route || (climb < 0 && !summary)) {   /* nothing to draw */
        set_text(p->msg, ov_ui_tr(route ? "Nessuna salita" : why));
        show(p->msg, true);
        show(p->body, false);
        return;
    }
    show(p->msg, false);
    show(p->body, true);
    char t[48];
    ov_point_t here = { 0 }, ahead = { 0 }, top = { 0 };
    p->have_grade = false;
    p->summary = summary;
    if (summary) {   /* all climbs done: the whole route */
        uint32_t total = route->total_cm ? route->total_cm : 1;
        if (p->climb != -2) { cprof_load(p, route, 0, total); p->climb = -2; }
        p->done = progress >= total ? p->n : (int)((uint64_t)progress * p->n / total);
        int32_t peak = p->ele[0];
        for (int i = 1; i <= p->n; i++) if (p->ele[i] > peak) peak = p->ele[i];
        if (p->chip) show(p->chip, false);
        if (p->head) cprof_head_set(p, ov_ui_tr("Salite finite"), false);
        if (p->foot_len) {
            snprintf(t, sizeof t, "%.1f %s", km_of(total / 1e5), unit_of("km"));
            set_text(p->foot_len, t);
            snprintf(t, sizeof t, ov_ui_tr("cima %d %s"), m_of(peak / 100.0), unit_of("m"));
            set_text(p->foot_top, t);
            lv_obj_align(p->foot_top, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
        }
        lv_obj_invalidate(p->graph);
        return;
    }
    uint32_t len = c.end_distance_cm - c.start_distance_cm;
    bool before = progress < c.start_distance_cm;
    if (climb != p->climb) { cprof_load(p, route, c.start_distance_cm, len); p->climb = climb; }
    p->done = progress > c.start_distance_cm ? (int)((uint64_t)(progress - c.start_distance_cm) * p->n / len) : 0;
    uint32_t at = before ? c.start_distance_cm : progress;
    uint32_t span = c.end_distance_cm - at < 10000 ? c.end_distance_cm - at : 10000;   /* the next 100 m */
    bool have = route->at(route->ctx, at, &here) && here.elevation_cm != OV_ELE_UNKNOWN;
    if (!before && have && span >= 2000 && route->at(route->ctx, at + span, &ahead) && ahead.elevation_cm != OV_ELE_UNKNOWN) {
        p->have_grade = true;
        p->grade = (ahead.elevation_cm - here.elevation_cm) * 100.0 / span;
    }
    if (p->head) {
        static const char *const k_cat[] = { "Cat. 4", "Cat. 3", "Cat. 2", "Cat. 1", "HC" };
        bool cat = c.category >= 1 && c.category <= 5;
        if (cat) set_text(p->chip, ov_ui_tr(k_cat[c.category - 1]));
        show(p->chip, cat);
        if (before && c.start_distance_cm - progress >= 100000) snprintf(t, sizeof t, ov_ui_tr("Salita tra %.1f %s"), km_of((c.start_distance_cm - progress) / 1e5), unit_of("km"));
        else if (before) snprintf(t, sizeof t, ov_ui_tr("Salita tra %d %s"), m_of((c.start_distance_cm - progress) / 1000 * 10), unit_of("m"));
        else snprintf(t, sizeof t, ov_ui_tr("Salita %d di %u"), climb + 1, (unsigned)route->climb_count);
        cprof_head_set(p, t, cat);
    }
    if (p->foot_len) {
        snprintf(t, sizeof t, "%.1f %s", km_of(len / 1e5), unit_of("km"));
        set_text(p->foot_len, t);
        if (route->at(route->ctx, c.end_distance_cm, &top) && top.elevation_cm != OV_ELE_UNKNOWN)
            snprintf(t, sizeof t, ov_ui_tr("cima %d %s"), m_of(top.elevation_cm / 100.0), unit_of("m"));
        else t[0] = 0;
        set_text(p->foot_top, t);
        lv_obj_align(p->foot_top, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
    }
    lv_obj_invalidate(p->graph);
}

/* ---------------------------------------------------------------- the route profile object (a cell of a data page) */
#define FLAT_SPAN_CM 10000   /* the height stands for 100 m at least: a flat route looks flat */
#define NO_CLIMB 0xFF
typedef struct {
    lv_obj_t *msg, *graph, *foot_len, *foot_top;
    int n, done;                        /* columns, columns already ridden */
    bool loaded;
    uint32_t gen;                       /* of the route in `ele` */
    const ov_palette_t *drawn;          /* the colours on screen */
    int32_t ele[PROF_MAX + 1];
    uint8_t band[PROF_MAX];             /* gradient colour of the climb in the column, or NO_CLIMB */
} rprof_t;

static void rprof_draw_cb(lv_event_t *e)
{
    const rprof_t *p = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    if (!p->loaded) return;
    int32_t lo = p->ele[0], hi = p->ele[0];
    for (int i = 1; i <= p->n; i++) {
        if (p->ele[i] < lo) lo = p->ele[i];
        if (p->ele[i] > hi) hi = p->ele[i];
    }
    double span = (double)hi - lo > FLAT_SPAN_CM ? (double)hi - lo : FLAT_SPAN_CM;
    int room = lv_area_get_height(&a) - 14;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    for (int i = 0; i < p->n; i++) {
        bool climb = p->band[i] != NO_CLIMB, done = i < p->done;
        int h = 6 + (int)((p->ele[i] - lo) / span * room);
        dsc.bg_color = lv_color_hex(climb ? ov_palette()->grade[p->band[i]] : ov_palette()->muted);
        dsc.bg_opa = climb ? (done ? LV_OPA_30 : LV_OPA_COVER) : done ? LV_OPA_20 : LV_OPA_50;
        lv_area_t col = { a.x1 + 2 * i, a.y2 - h + 1, a.x1 + 2 * i + 1, a.y2 };
        lv_draw_rect(layer, &dsc, &col);
    }
    prof_line_draw(layer, &a, p->ele, p->n, p->done, lo, span, room);
}

lv_obj_t *ov_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h, const char *title)
{
    lv_obj_t *o = ov_box(parent, x, y, w, h);
    rprof_t *p = calloc(1, sizeof *p);
    if (!p) return o;
    lv_obj_set_user_data(o, p);
    lv_obj_add_event_cb(o, cprof_free_cb, LV_EVENT_DELETE, p);
    const lv_font_t *small = ov_ui_font(&SMALL_FONT);
    p->n = (w - 4) / 2 > PROF_MAX ? PROF_MAX : (w - 4) / 2;
    if (p->n < 4) p->n = 4;
    lv_obj_t *head = ov_label(o, small, &ov_st.muted, title);
    lv_label_set_long_mode(head, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(head, 6, 4);
    lv_obj_set_size(head, w - 12, lv_font_get_line_height(small));
    lv_obj_set_style_text_align(head, LV_TEXT_ALIGN_CENTER, 0);
    p->graph = ov_box(o, (w - 2 * p->n) / 2, OV_CLIMBPROF_HEAD, 2 * p->n, h - OV_CLIMBPROF_HEAD - 18);
    lv_obj_add_event_cb(p->graph, rprof_draw_cb, LV_EVENT_DRAW_MAIN, p);
    lv_obj_add_event_cb(p->graph, prof_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(p->graph);
    p->foot_len = ov_label(o, small, &ov_st.muted, "");
    lv_obj_set_pos(p->foot_len, 6, h - 16);
    p->foot_top = ov_label(o, small, &ov_st.muted, "");
    lv_obj_align(p->foot_top, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
    p->msg = ov_label(o, ov_ui_font(&lv_font_montserrat_20), &ov_st.text, "");
    lv_obj_set_width(p->msg, w - 8);
    lv_obj_set_style_text_align(p->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(p->msg, LV_ALIGN_CENTER, 0, 0);
    return o;
}

/* elevation at the edges of the columns, and the steepest climb that touches each column */
static void rprof_load(rprof_t *p, const ov_track_t *route)
{
    uint32_t total = route->total_cm ? route->total_cm : 1;
    for (int i = 0; i <= p->n; i++) {
        ov_point_t q;
        bool ok = route->at(route->ctx, (uint32_t)((uint64_t)total * i / p->n), &q);
        p->ele[i] = ok && q.elevation_cm != OV_ELE_UNKNOWN ? q.elevation_cm : i ? p->ele[i - 1] : 0;
    }
    memset(p->band, NO_CLIMB, sizeof p->band);
    ovr_climb_t c;
    for (uint32_t k = 0; k < route->climb_count && route->climb(route->ctx, k, &c); k++) {
        if (c.end_distance_cm <= c.start_distance_cm) continue;
        uint8_t band = (uint8_t)ov_grade_band(c.average_gradient / 10000.0);
        int last = (int)((uint64_t)(c.end_distance_cm - 1) * p->n / total);
        for (int i = (int)((uint64_t)c.start_distance_cm * p->n / total); i <= last && i < p->n; i++)
            if (p->band[i] == NO_CLIMB || p->band[i] < band) p->band[i] = band;
    }
    p->loaded = true;
}

void ov_routeprof_update(lv_obj_t *o, const ov_track_t *route, uint32_t gen, uint32_t progress, const char *why)
{
    rprof_t *p = lv_obj_get_user_data(o);
    if (!p) return;
    bool draw = route && route->max_elevation_cm != OV_ELE_UNKNOWN;
    show(p->msg, !draw);
    show(p->graph, draw);
    show(p->foot_len, draw);
    show(p->foot_top, draw);
    if (!draw) {
        set_text(p->msg, ov_ui_tr(route ? "Quote assenti" : why));
        return;
    }
    bool changed = !p->loaded || p->gen != gen || p->drawn != ov_palette();
    if (!p->loaded || p->gen != gen) rprof_load(p, route);
    p->gen = gen;
    p->drawn = ov_palette();
    int done = progress >= route->total_cm ? p->n : (int)((uint64_t)progress * p->n / route->total_cm);
    changed |= done != p->done;
    p->done = done;
    char t[48];
    snprintf(t, sizeof t, "%.1f %s", km_of(route->total_cm / 1e5), unit_of("km"));
    set_text(p->foot_len, t);
    snprintf(t, sizeof t, ov_ui_tr("cima %d %s"), m_of(route->max_elevation_cm / 100.0), unit_of("m"));
    if (strcmp(lv_label_get_text(p->foot_top), t)) {
        lv_label_set_text(p->foot_top, t);
        lv_obj_align(p->foot_top, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
    }
    if (changed) lv_obj_invalidate(p->graph);
}

static void number_build(lv_obj_t *scr, widget_t *w, int x, int y, int cw, int ch)
{
    lv_obj_t *c = cell(scr, x, y, cw, ch);
    bool corners = w->src == DS_SPEED_CURRENT && cw > 200 && ch >= 90;
    caption(c, cw, LV_TEXT_ALIGN_CENTER, *w->label ? w->label : source_name(w->src));
    value_cell(w, c, cw, ch, source_unit(w->src));
    if (corners) {   /* large cell: average and maximum in the corners */
        w->avg = caption(c, cw, LV_TEXT_ALIGN_LEFT, "");
        w->max = caption(c, cw, LV_TEXT_ALIGN_RIGHT, "");
    }
}

static void climb_build(lv_obj_t *scr, widget_t *w, int x, int y, int cw, int ch)
{
    w->card = cell(scr, x, y, cw, ch);
    w->icon = ov_icon_create(w->card, 10, 9, 16, OV_ICON_FLAG);
    w->title = ov_label(w->card, ov_ui_font(&lv_font_montserrat_14), &ov_st.muted, "");
    lv_obj_set_pos(w->title, 32, 8);
    w->extra = ov_label(w->card, ov_ui_font(&lv_font_montserrat_14), &ov_st.text, "");
    lv_obj_align(w->extra, LV_ALIGN_TOP_RIGHT, -10, cw > 200 ? 8 : 26);
    w->text = ov_label(w->card, ov_ui_font(&lv_font_montserrat_20), &ov_st.text, "");
    w->prof_n = (cw - 16) / 2 > PROF_MAX ? PROF_MAX : (cw - 16) / 2;
    int top = cw > 200 ? 32 : 44;
    w->prof = ov_box(w->card, 8, top, 2 * w->prof_n, ch - top - 6 > 8 ? ch - top - 6 : 8);
    lv_obj_add_event_cb(w->prof, prof_draw_cb, LV_EVENT_DRAW_MAIN, w);
    w->was_alert = w->prof_climb = -1;
}

/* ---------------------------------------------------------------- map: route line only, no base map */
static void map_load(const ov_track_t *route)
{
    s_map_n = 0;
    if (!s_map) s_map = malloc(sizeof *s_map);
    if (!route || !s_map) return;
    for (uint32_t i = 0; i < MAP_POINTS; i++) {
        ov_point_t p;
        if (!route->at(route->ctx, (uint32_t)((uint64_t)route->total_cm * i / (MAP_POINTS - 1)), &p)) return;
        s_map->lat[i] = p.lat;
        s_map->lon[i] = p.lon;
        s_map_n = i + 1;
    }
}

static void map_update(widget_t *w, const ov_track_t *route, uint32_t progress)
{
    ov_point_t pos;
    if (!route || s_map_n < 2 || !route->at(route->ctx, progress, &pos)) return;
    const ov_track_t *h = route;
    int mw = w->map_w, mh = w->map_h;
    double k = cos(((double)h->min_lat + h->max_lat) / 2e7 * 3.14159265358979 / 180);
    double wx = ((double)h->max_lon - h->min_lon) * k, wy = (double)h->max_lat - h->min_lat;
    double sx = wx > 0 ? (mw - 24) / wx : 1e9, sy = wy > 0 ? (mh - 24) / wy : 1e9;
    double scale = (sx < sy ? sx : sy) * k_zoom[s_zoom];
    double clon = s_zoom ? pos.lon : ((double)h->min_lon + h->max_lon) / 2;
    double clat = s_zoom ? pos.lat : ((double)h->min_lat + h->max_lat) / 2;
    for (uint32_t i = 0; i < s_map_n; i++) {
        s_map->line[i].x = (lv_value_precise_t)(mw / 2 + (s_map->lon[i] - clon) * k * scale);
        s_map->line[i].y = (lv_value_precise_t)(mh / 2 - (s_map->lat[i] - clat) * scale);
    }
    lv_line_set_points(w->line, s_map->line, s_map_n);
    lv_obj_invalidate(w->card);
    lv_obj_set_pos(w->marker, (int)(mw / 2 + (pos.lon - clon) * k * scale) - 8,
                   (int)(mh / 2 - (pos.lat - clat) * scale) - 8);
    lv_label_set_text_fmt(w->zoom_label, "x%d", k_zoom[s_zoom]);
}

bool ov_screen_zoom(int index, int delta)
{
    const page_t *p = s_page[index];
    for (int i = 0; i < p->count; i++) {
        if (p->widget[i].kind != W_MAP) continue;
        int z = s_zoom + delta, max = (int)(sizeof k_zoom / sizeof *k_zoom) - 1;
        s_zoom = z < 0 ? 0 : z > max ? max : z;
        return true;
    }
    return false;
}

int ov_screen_widget_at(int index, int x, int y)
{
    const page_t *p = s_page[index];
    for (int i = 0; i < p->count; i++) {
        const widget_t *w = &p->widget[i];
        if (w->kind != W_NUMBER && w->kind != W_CLOCK) continue;
        if (x >= w->x * 240 / p->columns && x < (w->x + w->w) * 240 / p->columns
            && y >= TOP + w->y * (320 - TOP) / p->rows && y < TOP + (w->y + w->h) * (320 - TOP) / p->rows)
            return i;
    }
    return -1;
}

static void zoom_cb(lv_event_t *e) { ov_ui_zoom((int)(intptr_t)lv_event_get_user_data(e)); }

static void map_build(lv_obj_t *scr, widget_t *w, int x, int y, int cw, int ch, const ov_track_t *route)
{
    w->card = cell(scr, x, y, cw, ch);
    w->map_w = cw;
    w->map_h = ch;
    map_load(route);
    w->line = lv_line_create(w->card);
    lv_obj_set_style_line_width(w->line, 5, 0);
    lv_obj_add_style(w->line, &ov_st.line_nav, 0);
    lv_obj_set_style_line_rounded(w->line, true, 0);
    w->marker = ov_box(w->card, -30, -30, 16, 16);               /* ring in the background colour around a dot */
    lv_obj_add_style(w->marker, &ov_st.screen, 0);
    lv_obj_set_style_radius(w->marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *dot = ov_box(w->marker, 3, 3, 10, 10);
    lv_obj_add_style(dot, &ov_st.fill_accent, 0);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    w->zoom_label = ov_label(w->card, ov_ui_font(&lv_font_montserrat_14), &ov_st.muted, route ? "" : "no route");
    lv_obj_set_pos(w->zoom_label, 8, 4);
    if (cw < 200 || ch < 140) return;
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = ov_box(w->card, cw - 34, ch - 66 + i * 32, 28, 28);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(b, 2);
        lv_obj_add_style(b, &ov_st.fill_surface, 0);
        lv_obj_center(ov_label(b, ov_ui_font(&lv_font_montserrat_20), &ov_st.text, i ? "-" : "+"));
        lv_obj_add_event_cb(b, zoom_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)(i ? -1 : 1));
    }
}

static void clock_build(lv_obj_t *scr, widget_t *w, int x, int y, int cw, int ch)
{
    lv_obj_t *c = cell(scr, x, y, cw, ch);
    caption(c, cw, LV_TEXT_ALIGN_CENTER, *w->label ? w->label : "Ora");
    value_cell(w, c, cw, ch, "");
}

void ov_screen_build(int index, lv_obj_t *scr, lv_event_cb_t menu_cb, const ov_track_t *route)
{
    page_t *p = s_page[index];
    p->was_fix = p->was_low = -1;

    /* own status strip: kept (the update code writes to it) but hidden, the application's bar is shown instead */
    lv_obj_t *hid = ov_box(scr, 0, 0, 240, TOP);
    lv_obj_add_flag(hid, LV_OBJ_FLAG_HIDDEN);
    p->clock = ov_label(hid, ov_ui_font(&lv_font_montserrat_14), &ov_st.text, "--:--");
    lv_obj_set_pos(p->clock, 8, 5);
    p->gps = ov_icon_create(hid, 56, 6, 14, OV_ICON_GPS);
    p->theme_icon = ov_icon_create(hid, 78, 5, 16, OV_ICON_SUN);
    lv_obj_add_style(p->theme_icon, &ov_st.muted, 0);
    p->theme_auto = ov_label(hid, ov_ui_font(&lv_font_montserrat_14), &ov_st.muted, "");
    lv_obj_set_pos(p->theme_auto, 96, 5);
    p->pause = ov_label(hid, ov_ui_font(&lv_font_montserrat_14), &ov_st.warn, "");
    lv_obj_set_pos(p->pause, 112, 5);
    p->batt_icon = ov_icon_create(hid, 158, 5, 16, OV_ICON_BATTERY);
    p->batt = ov_label(hid, ov_ui_font(&lv_font_montserrat_14), &ov_st.text, "--");
    lv_obj_set_pos(p->batt, 177, 5);
    if (menu_cb) {   /* the application passes none: no settings button on the ride pages */
        lv_obj_t *menu = ov_box(hid, 214, 3, 24, 22);
        lv_obj_add_flag(menu, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(menu, 12);
        lv_obj_add_event_cb(menu, menu_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_add_style(ov_icon_create(menu, 4, 2, 18, OV_ICON_MENU), &ov_st.text, 0);
    }

    for (int i = 0; i < p->count; i++) {
        widget_t *w = &p->widget[i];
        int x0 = w->x * 240 / p->columns, x1 = (w->x + w->w) * 240 / p->columns;
        int y0 = TOP + w->y * (320 - TOP) / p->rows, y1 = TOP + (w->y + w->h) * (320 - TOP) / p->rows;
        if (w->kind == W_NUMBER) number_build(scr, w, x0, y0, x1 - x0, y1 - y0);
        else if (w->kind == W_CLIMB) climb_build(scr, w, x0, y0, x1 - x0, y1 - y0);
        else if (w->kind == W_CLOCK) clock_build(scr, w, x0, y0, x1 - x0, y1 - y0);
        else if (w->kind == W_MAP) map_build(scr, w, x0, y0, x1 - x0, y1 - y0, route);
        else {
            lv_obj_t *c = cell(scr, x0, y0, x1 - x0, y1 - y0);
            caption(c, x1 - x0, LV_TEXT_ALIGN_CENTER, w->kind == W_TEXT ? w->label : "n/d");
        }
        if (y0 > TOP) lv_obj_add_style(ov_box(scr, x0, y0, x1 - x0, 1), &ov_st.line, 0);
        if (x0) lv_obj_add_style(ov_box(scr, x0, y0, 1, y1 - y0), &ov_st.line, 0);
    }
}

/* ---------------------------------------------------------------- refresh */
/* `profile`: the climb to draw, or NULL; without a profile the value sits in the middle of the card */
static void band(widget_t *w, ov_icon_t icon, bool alert, const char *title, const char *value, const char *extra, bool profile)
{
    ov_icon_set(w->icon, icon);
    if (w->was_alert != alert) {
        w->was_alert = alert;
        if (alert) lv_obj_add_style(w->card, &ov_st.fill_warn, 0);
        else lv_obj_remove_style(w->card, &ov_st.fill_warn, 0);
        recolor(w->icon, alert ? &ov_st.on_accent : &ov_st.nav);
        recolor(w->title, alert ? &ov_st.on_accent : &ov_st.muted);
        recolor(w->text, alert ? &ov_st.on_accent : &ov_st.text);
    }
    set_text(w->title, title);
    if (profile) {                       /* distance and climb share the header; the profile fills the rest */
        set_text(w->text, "");
        set_text(w->extra, extra);
        lv_obj_remove_flag(w->prof, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(w->prof);
    } else {
        set_text(w->text, value);
        set_text(w->extra, "");
        lv_obj_set_pos(w->text, 32, 36);
        lv_obj_add_flag(w->prof, LV_OBJ_FLAG_HIDDEN);
    }
}

static void profile_load(widget_t *w, const ov_track_t *route, int index, const ovr_climb_t *c, uint32_t progress)
{
    uint32_t len = c->end_distance_cm - c->start_distance_cm;
    if (index != w->prof_climb) {
        for (int i = 0; i <= w->prof_n; i++) {
            ov_point_t p;
            bool ok = route->at(route->ctx, c->start_distance_cm + (uint32_t)((uint64_t)len * i / w->prof_n), &p);
            w->ele[i] = ok && p.elevation_cm != OV_ELE_UNKNOWN ? p.elevation_cm : i ? w->ele[i - 1] : 0;
        }
        w->prof_climb = index;
        w->climb_len = len;
    }
    w->prof_done = progress > c->start_distance_cm ? (int)((uint64_t)(progress - c->start_distance_cm) * w->prof_n / len) : 0;
}

static void climb_update(widget_t *w, const ov_track_t *route, uint32_t progress, bool has_fix, bool low)
{
    char t[48];
    /* card: alerts first, then the climb in progress, the next climb, the next waypoint, the destination */
    ovr_climb_t c;
    int climb = -1;
    if (route)
        for (uint32_t i = 0; i < route->climb_count && climb < 0; i++)
            if (route->climb(route->ctx, i, &c) && c.end_distance_cm > progress) climb = (int)i;
    double rem, up;
    const char *point = NULL;
    uint32_t point_cm = 0;
    if (route && route->next_point && !route->next_point(route->ctx, progress, &point, &point_cm)) point = NULL;
    if (!has_fix && s_gps_band) {
        band(w, OV_ICON_WARN, true, "Attenzione", "GPS assente", "", false);
    } else if (low) {
        band(w, OV_ICON_WARN, true, "Attenzione", "Batteria scarica", "", false);
    } else if (climb >= 0 && progress >= c.start_distance_cm && number(DS_CLIMB_DISTANCE_REM, &rem)
               && number(DS_CLIMB_ASCENT_REM, &up)) {
        snprintf(t, sizeof t, "%.1f %s  +%d %s", km_of(rem / 1000), unit_of("km"), m_of(up), unit_of("m"));
        profile_load(w, route, climb, &c, progress);
        band(w, OV_ICON_SLOPE, false, "Salita", "", t, true);
    } else if (climb >= 0 && progress < c.start_distance_cm && c.start_distance_cm - progress <= 200000) {
        char title[32];
        snprintf(title, sizeof title, ov_ui_tr("Tra %.1f %s"), km_of((c.start_distance_cm - progress) / 1e5), unit_of("km"));
        snprintf(t, sizeof t, "%.1f%%", c.average_gradient / 100.0);
        profile_load(w, route, climb, &c, progress);
        band(w, OV_ICON_SLOPE, false, title, "", t, true);
    } else if (point) {
        uint32_t left = point_cm - progress;
        if (left < 100000) snprintf(t, sizeof t, "%d %s", m_of(left / 1000 * 10), unit_of("m"));
        else snprintf(t, sizeof t, "%.1f %s", km_of(left / 1e5), unit_of("km"));
        band(w, OV_ICON_FLAG, false, point, t, "", false);
    } else if (number(DS_NAV_DEST_DISTANCE, &rem)) {
        snprintf(t, sizeof t, "%.1f %s", km_of(rem / 1000), unit_of("km"));
        band(w, OV_ICON_FLAG, false, "All'arrivo", t, "", false);
    } else {
        band(w, OV_ICON_FLAG, false, "Percorso", "--", "", false);
    }
}

void ov_screen_update(int index, const ov_track_t *route, uint32_t progress, bool paused, bool clock_known, int minutes)
{
    page_t *p = s_page[index];
    char t[48];
    double v, avg, batt;
    ds_sample_t fix;

    if (clock_known) snprintf(t, sizeof t, "%02d:%02d", ov_ui_hour(minutes / 60), minutes % 60);
    else snprintf(t, sizeof t, "--:--");
    set_text(p->clock, t);
    ds_read(DS_GNSS_FIX, &fix);
    bool has_fix = fix.state == DS_VALID && fix.value.enum_index > 0;
    if (p->was_fix != has_fix) { p->was_fix = has_fix; recolor(p->gps, has_fix ? &ov_st.nav : &ov_st.warn); }
    ov_icon_set(p->theme_icon, ov_ui_night() ? OV_ICON_MOON : OV_ICON_SUN);
    set_text(p->theme_auto, ov_ui_theme_mode_now() == OV_THEME_AUTO ? "A" : "");
    set_text(p->pause, paused ? "PAUSA" : "");
    bool low = false;
    if (number(DS_BATTERY_LEVEL, &batt)) {
        low = batt < LOW_BATTERY;
        snprintf(t, sizeof t, "%.0f%%", batt * 100);
    } else {
        snprintf(t, sizeof t, "--");
    }
    set_text(p->batt, t);
    if (p->was_low != low) {
        p->was_low = low;
        recolor(p->batt_icon, low ? &ov_st.warn : &ov_st.text);
        recolor(p->batt, low ? &ov_st.warn : &ov_st.text);
    }

    for (int i = 0; i < p->count; i++) {
        widget_t *w = &p->widget[i];
        if (w->kind == W_CLIMB) climb_update(w, route, progress, has_fix, low);
        if (w->kind == W_MAP) map_update(w, route, progress);
        if (w->kind == W_CLOCK) {
            if (clock_known) snprintf(t, sizeof t, "%02d:%02d", ov_ui_hour(minutes / 60), minutes % 60);
            else snprintf(t, sizeof t, "--");
            num_set(w, w->value, t);
        }
        if (w->kind != W_NUMBER) continue;
        format(w->src, t, sizeof t);
        num_set(w, w->value, t);
        if (w->avg) {
            if (number(DS_SPEED_AVERAGE, &avg) && avg > 0)   /* arrow: above or below the average */
                snprintf(t, sizeof t, "%s%.1f", !number(w->src, &v) ? "" : v >= avg ? LV_SYMBOL_UP " "
                         : LV_SYMBOL_DOWN " ", km_of(avg * 3.6));
            else
                t[0] = 0;
            set_text(w->avg, t);
            if (number(DS_SPEED_MAX, &v)) snprintf(t, sizeof t, "max %.1f", km_of(v * 3.6));
            else t[0] = 0;
            set_text(w->max, t);
        }
    }
}

void ov_screen_set_gps_band(bool on) { s_gps_band = on; }
