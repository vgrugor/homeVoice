// Обличчя Alexa і Стани. Екран 160×128 (ST7735 у горизонтальній орієнтації).
#include "ui.h"

#include "lvgl.h"

#define SCREEN_W 160
#define SCREEN_H 128

#define COLOR_BG     lv_color_hex(0x0B1320)
#define COLOR_FACE   lv_color_hex(0xF5F7FA)
#define COLOR_LISTEN lv_color_hex(0x22D3EE)
#define COLOR_THINK  lv_color_hex(0xFBBF24)
#define COLOR_SPEAK  lv_color_hex(0x34D399)

#define EYE_W 18
#define EYE_H 26
#define EYE_Y 34            // верхній край очей у спокої
#define EYE_L_X 47
#define EYE_R_X 95
#define MOUTH_CY 86         // центр рота по вертикалі
#define LABEL_FONT_PX 16

static lv_obj_t *frame;       // рамка, що пульсує, поки пристрій слухає
static lv_obj_t *eye_l, *eye_r;
static lv_obj_t *smile;       // усмішка спокою
static lv_obj_t *mouth;       // рот, що рухається, поки пристрій говорить
static lv_obj_t *dots[3];     // три крапки, поки пристрій думає
static lv_obj_t *label;
static const lv_font_t *label_font;

// ---------------------------------------------------------------- будова

static lv_obj_t *plain(lv_obj_t *parent, int32_t w, int32_t h, lv_color_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

void ui_init(const void *ttf_data, size_t ttf_size)
{
    label_font = NULL;
    if (ttf_data != NULL) {
        label_font = lv_tiny_ttf_create_data(ttf_data, ttf_size, LABEL_FONT_PX);
    }
    if (label_font == NULL) {
        label_font = LV_FONT_DEFAULT;
    }

    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    frame = lv_obj_create(scr);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, SCREEN_W, SCREEN_H);
    lv_obj_set_style_border_width(frame, 3, 0);
    lv_obj_set_style_radius(frame, 12, 0);
    lv_obj_set_style_border_color(frame, COLOR_LISTEN, 0);
    lv_obj_set_clickable(frame, false);
    lv_obj_set_scrollable(frame, false);

    eye_l = plain(scr, EYE_W, EYE_H, COLOR_FACE);
    eye_r = plain(scr, EYE_W, EYE_H, COLOR_FACE);

    smile = lv_arc_create(scr);
    lv_obj_set_size(smile, 44, 44);
    lv_obj_set_pos(smile, (SCREEN_W - 44) / 2, MOUTH_CY - 36);
    lv_arc_set_bg_angles(smile, 40, 140);   // 90° — низ кола, тож це усмішка
    lv_obj_remove_style(smile, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_opa(smile, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(smile, COLOR_FACE, LV_PART_MAIN);
    lv_obj_set_style_arc_width(smile, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(smile, true, LV_PART_MAIN);
    lv_obj_set_clickable(smile, false);

    mouth = plain(scr, 26, 6, COLOR_FACE);

    for (int i = 0; i < 3; i++) {
        dots[i] = plain(scr, 7, 7, COLOR_THINK);
        lv_obj_set_pos(dots[i], SCREEN_W / 2 - 18 + i * 14, MOUTH_CY - 3);
    }

    label = lv_label_create(scr);
    lv_obj_set_style_text_font(label, label_font, 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -6);

    ui_show_idle();
}

// ---------------------------------------------------------------- анімації

static void set_eye_h(void *obj, int32_t h)
{
    // Кліпання: око стискається до центру, а не до верхнього краю.
    lv_obj_t *eye = obj;
    lv_obj_set_height(eye, h);
    lv_obj_set_y(eye, EYE_Y + (EYE_H - h) / 2);
}

static void set_mouth_h(void *obj, int32_t h)
{
    lv_obj_set_height(obj, h);
    lv_obj_set_y(obj, MOUTH_CY - h / 2);
}

static void set_border_opa(void *obj, int32_t v)
{
    lv_obj_set_style_border_opa(obj, (lv_opa_t)v, 0);
}

static void set_bg_opa(void *obj, int32_t v)
{
    lv_obj_set_style_bg_opa(obj, (lv_opa_t)v, 0);
}

static void start_anim(void *var, lv_anim_exec_xcb_t cb, int32_t from, int32_t to,
                       uint32_t ms, uint32_t delay, uint32_t repeat_delay, bool back)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_repeat_delay(&a, repeat_delay);
    if (back) {
        lv_anim_set_reverse_duration(&a, ms);
    }
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

// ---------------------------------------------------------------- стани

static void reset(void)
{
    lv_obj_t *all[] = {frame, eye_l, eye_r, smile, mouth, dots[0], dots[1], dots[2]};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        lv_anim_delete(all[i], NULL);
    }
    lv_obj_set_hidden(frame, true);
    lv_obj_set_hidden(smile, true);
    lv_obj_set_hidden(mouth, true);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_hidden(dots[i], true);
    }
    lv_obj_set_style_translate_x(eye_l, 0, 0);
    lv_obj_set_style_translate_x(eye_r, 0, 0);
    lv_obj_set_style_translate_y(eye_l, 0, 0);
    lv_obj_set_style_translate_y(eye_r, 0, 0);
    lv_obj_set_pos(eye_l, EYE_L_X, EYE_Y);
    lv_obj_set_pos(eye_r, EYE_R_X, EYE_Y);
    lv_obj_set_height(eye_l, EYE_H);
    lv_obj_set_height(eye_r, EYE_H);
    lv_label_set_text(label, "");
}

static void show_label(const char *text, lv_color_t color)
{
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -6);
}

void ui_show_idle(void)
{
    reset();
    lv_obj_set_hidden(smile, false);
    // Кліпає приблизно раз на 4 с.
    start_anim(eye_l, set_eye_h, EYE_H, 3, 90, 3000, 3800, true);
    start_anim(eye_r, set_eye_h, EYE_H, 3, 90, 3000, 3800, true);
}

void ui_show_phase(ui_phase_t phase)
{
    reset();
    switch (phase) {
    case UI_PHASE_LISTENING:
        lv_obj_set_hidden(frame, false);
        lv_obj_set_hidden(smile, false);
        start_anim(frame, set_border_opa, LV_OPA_20, LV_OPA_COVER, 600, 0, 0, true);
        show_label("Слухаю", COLOR_LISTEN);
        break;

    case UI_PHASE_THINKING:
        // Погляд угору й убік, замість рота — три крапки, що спалахують по черзі.
        lv_obj_set_style_translate_x(eye_l, 5, 0);
        lv_obj_set_style_translate_x(eye_r, 5, 0);
        lv_obj_set_style_translate_y(eye_l, -6, 0);
        lv_obj_set_style_translate_y(eye_r, -6, 0);
        for (int i = 0; i < 3; i++) {
            lv_obj_set_hidden(dots[i], false);
            start_anim(dots[i], set_bg_opa, LV_OPA_20, LV_OPA_COVER, 350, i * 200, 300, true);
        }
        show_label("Думаю", COLOR_THINK);
        break;

    case UI_PHASE_SPEAKING:
        lv_obj_set_hidden(mouth, false);
        lv_obj_set_x(mouth, (SCREEN_W - 26) / 2);
        start_anim(mouth, set_mouth_h, 5, 16, 160, 0, 40, true);
        show_label("Говорю", COLOR_SPEAK);
        break;
    }
}
