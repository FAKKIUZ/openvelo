/* openvelo: layout of a data page cell, see ov_cell.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "ov_cell.h"
#include "ov_fonts.h"
#include "ui_fonts.h"

#define UNIT_GAP 2 /* between the value and its unit */
#define CAP_GAP 6  /* between the name and the unit on its line, */
#define CAP_LEAST 3 /* down to this to fit both */

/* Shorter words for the names of fields.c, used only in a cell where the whole name does not fit (with its unit). The first match of the language is replaced. */
static const struct { uint8_t lang; const char *from, *to; } k_short[] = {
    { LANG_EN, "Spd Sensor", "Sensor" },
    { LANG_EN, "Cadence", "Cad." },
    { LANG_RU, "Время поездки", "В пути" },
    { LANG_RU, "Время пред. круга", "Пред. круг" },
    { LANG_RU, "Длина пред. круга", "Пред. круг" },
    { LANG_RU, "Длина круга", "Дл. круга" },
    { LANG_RU, "Скорость", "Скор." },
    { LANG_RU, "Датчик скор.", "Датчик" },
    { LANG_RU, "Зона мощности", "Зона мощн." },
    { LANG_RU, "Мощность", "Мощн." },
    { LANG_RU, "Температура", "Темп-ра" },
    { LANG_RU, "Давление", "Давл." },
    { LANG_RU, "Батарея", "Бат." },
    { LANG_RU, "Высота", "Выс." },
    { LANG_RU, "Расход энергии", "Расход" },
    { LANG_RU, "макс. пульса", "макс. ЧСС" },
    { LANG_RU, "порог. пульса", "порог. ЧСС" },
    { LANG_RU, "Передняя звезда", "Пер. звезда" },
    { LANG_RU, "Следующая точка", "След. точка" },
    { LANG_RU, "Осталось ехать", "Осталось" },
    { LANG_RU, "Подъём через", "До подъёма" },
    { LANG_RU, "Подъём: осталось", "До вершины" },
    { LANG_RU, "Средний уклон", "Ср. уклон" },
    { LANG_IT, "Velocità", "Vel." },
    { LANG_IT, "Cadenza", "Cad." },
    { LANG_IT, "Sensore vel.", "Sensore" },
    { LANG_IT, "Potenza", "Pot." },
    { LANG_IT, "Pressione", "Press." },
    { LANG_IT, "Batteria", "Batt." },
    { LANG_IT, "Dist. giro prec.", "Giro prec." },
    { LANG_IT, "Prossimo punto", "Pross. punto" },
    { LANG_IT, "Tempo che manca", "Manca" },
    { LANG_IT, "Salita: mancano", "Fine salita" },
    { LANG_ES, "Velocidad", "Vel." },
    { LANG_ES, "Cadencia", "Cad." },
    { LANG_ES, "Sensor vel.", "Sensor" },
    { LANG_ES, "Potencia", "Pot." },
    { LANG_ES, "Presión", "Pres." },
    { LANG_ES, "Batería", "Bat." },
    { LANG_ES, "Próximo punto", "Próx. punto" },
    { LANG_FR, "Vitesse", "Vit." },
    { LANG_FR, "Cadence", "Cad." },
    { LANG_FR, "Capteur vit.", "Capteur" },
    { LANG_FR, "Puissance", "Puiss." },
    { LANG_FR, "Pression", "Press." },
    { LANG_FR, "Dist. tour préc.", "Tour préc." },
    { LANG_FR, "Reste parcours", "Reste" },
    { LANG_FR, "Prochain point", "Proch. point" },
    { LANG_FR, "Montée : reste", "Fin montée" },
    { LANG_DE, "Trittfreq.", "Trittf." },
    { LANG_DE, "Temposensor", "Sensor" },
    { LANG_DE, "Luftdruck", "Druck" },
    { LANG_DE, "Rundentempo", "Runde" },
    { LANG_DE, "Vorrundendist.", "Vorrunde" },
    { LANG_CS, "Rychlost", "Rychl." },
    { LANG_CS, "Nadm. výška", "Výška" },
    { LANG_CS, "Kadence", "Kad." },
    { LANG_CS, "Senzor rychl.", "Senzor" },
    { LANG_CS, "Rychl. okruhu", "Okruh" },
};

static lv_point_t text_size(const char *text, const lv_font_t *f)
{
    lv_point_t z = { 0, 0 };
    if (*text) lv_text_get_size(&z, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z;
}

/* false when the language has no shorter form of the name */
static bool shorten(language_t lang, const char *name, char *out, size_t n)
{
    for (size_t i = 0; i < sizeof k_short / sizeof k_short[0]; i++) {
        const char *at = k_short[i].lang == lang ? strstr(name, k_short[i].from) : NULL;
        if (!at) continue;
        snprintf(out, n, "%.*s%s%s", (int)(at - name), name, k_short[i].to, at + strlen(k_short[i].from));
        return true;
    }
    return false;
}

bool ov_cell_no_data(const char *text)
{
    return *text && strspn(text, "-:") == strlen(text);
}

/* the narrowest text a number is measured as, so that the font stays the same from 9.9 to 10.0 and from 99 to 100 */
static void least_text(const char *text, char *out, size_t n)
{
    const char *dot = strchr(text, '.');
    if (strspn(text, "-.0123456789") != strlen(text)) snprintf(out, n, "%s", text);
    else snprintf(out, n, "%s%s", dot ? "88" : "888", dot ? dot : "");
}

/* Largest font that fits `w` x `h`. Numbers use the bold digits of the canvas, anything else (a compass point) the text font. */
static const lv_font_t *pick_font(int w, int h, const char *text)
{
    static const lv_font_t *const num[] = { &ov_font_num_112, &ov_font_num_72, &ov_font_num_54, &ov_font_num_36,
                                            &ov_font_num_28, &ov_font_num_22 };
    static const lv_font_t *const txt[] = { &lv_font_montserrat_48, &lv_font_montserrat_28,
                                            &lv_font_montserrat_20, &lv_font_montserrat_14 };
    bool digits = *text && strspn(text, "-./0123456789:") == strlen(text);
    int n = digits ? 6 : 4;
    char least[32];
    least_text(text, least, sizeof least);
    for (int i = 0; i < n; i++) {
        const lv_font_t *f = digits ? num[i] : ui_font(txt[i]);
        lv_point_t v = text_size(text, f);
        if (digits) v.x = LV_MAX(v.x, text_size(least, f).x);
        if (v.y <= h && v.x <= w) return f;
    }
    return digits ? &ov_font_num_22 : ui_font(&lv_font_montserrat_14);
}

/* The unit goes on the line of the name, so that the values of neighbour cells stay in line; when the two do not fit there,
 * beside the value. A value takes at most 6 tenths of the height: air around it, and the same font from two rows up in the
 * editor, where the cells are lower. */
void ov_cell_layout(ov_cell_t *c, language_t lang, int w, int h, const char *name, bool may_shorten, const char *unit,
                    const char *text, const lv_font_t *keep)
{
    const lv_font_t *small = ui_font(&lv_font_montserrat_12);
    bool no_data = ov_cell_no_data(text);
    int room = w - 2 * CELL_PAD_H, area = h - CELL_NAME_H - CELL_PAD_V;

    /* the name is chosen with the unit in mind even without data: it does not change when a sensor drops */
    lv_point_t u = text_size(unit, small);
    int with = u.x ? CAP_LEAST + u.x : 0;
    snprintf(c->name, sizeof c->name, "%s", name);
    int nw = text_size(c->name, small).x;
    if (may_shorten && nw + with > room && shorten(lang, name, c->name, sizeof c->name)) nw = text_size(c->name, small).x;

    c->unit_on = u.x && !no_data;
    bool line = c->unit_on && nw + with <= room;
    bool beside = c->unit_on && !line;
    int gap = LV_MIN(CAP_GAP, room - nw - u.x);
    c->name_w = line ? nw : room;
    c->name_x = line ? -(gap + u.x) / 2 : 0;

    int side = beside ? UNIT_GAP + u.x : 0;
    c->font = no_data && keep ? keep : pick_font(room - side, LV_MIN(area, h * 6 / 10), text);
    lv_point_t v = text_size(text, c->font);
    c->val_x = -side / 2;
    c->val_y = CELL_NAME_H + (area - v.y) / 2;
    c->unit_x = line ? (nw + gap) / 2 : beside ? (v.x + UNIT_GAP) / 2 : 0;
    c->unit_y = line ? CELL_PAD_V : c->val_y + v.y - c->font->base_line - u.y + small->base_line;   /* same baseline */
}
