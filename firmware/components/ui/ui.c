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
#define COLOR_TEAR   lv_color_hex(0x60A5FA)
#define COLOR_SLEEP  lv_color_hex(0x93C5FD)

#define EYE_W 18
#define EYE_H 26
#define EYE_Y 34            // верхній край очей у спокої
#define EYE_L_X 47
#define EYE_R_X 95
#define MOUTH_CY 86         // центр рота по вертикалі
#define EYE_CY (EYE_Y + EYE_H / 2)
#define LABEL_FONT_PX 16
#define RING_FONT_PX 24     // мітка Таймера під час Дзвінка
#define NOTE_MS 10000       // скільки тримається текст show_text
#define COLOR_TIMER  lv_color_hex(0xFBBF24)

static lv_obj_t *frame;       // рамка, що пульсує, поки пристрій слухає
static lv_obj_t *eye_l, *eye_r;
static lv_obj_t *smile;       // усмішка спокою
static lv_obj_t *mouth;       // рот, що рухається, поки пристрій говорить
static lv_obj_t *dots[3];     // три крапки, поки пристрій думає
static lv_obj_t *label;
static lv_obj_t *happy_l, *happy_r;  // очі-дужки «^ ^»
static lv_obj_t *frown;       // сумний рот
static lv_obj_t *tear;
static lv_obj_t *badge;       // «?» або «z Z» у куті
static const lv_font_t *label_font;
static const lv_font_t *ring_font;
static lv_obj_t *countdown;   // відлік найближчого Таймера внизу екрана спокою
static lv_obj_t *ring_label;  // мітка Таймера, що дзвонить
static lv_obj_t *note;        // текст show_text угорі
static lv_obj_t *session_track, *session_bar;  // скільки лишилось до кінця Сесії
static lv_obj_t *battery;     // значок роботи від акумуляторів
static bool on_battery;
static int32_t session_px;    // ширина смужки; 0 — Сесії немає
static lv_timer_t *note_timer;
static bool face_mode;        // показано обличчя (спокій або емоція), а не Стан
static bool idle_face;        // показано саме спокій
static bool ring_pending;     // мітка Дзвінка чекає на Звернення й замінює спокій
static bool asleep;           // Сон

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

static lv_obj_t *arc(lv_obj_t *parent, int32_t size, int32_t from, int32_t to, int32_t width)
{
    // Кути LVGL: 0° — праворуч, 90° — низ кола.
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, size, size);
    lv_arc_set_bg_angles(a, from, to);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, COLOR_FACE, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_clickable(a, false);
    return a;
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
    ring_font = ttf_data ? lv_tiny_ttf_create_data(ttf_data, ttf_size, RING_FONT_PX) : NULL;
    if (ring_font == NULL) {
        ring_font = label_font;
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

    smile = arc(scr, 44, 40, 140, 4);   // нижня частина кола — усмішка
    happy_l = arc(scr, 24, 200, 340, 5); // верхня частина — очі «^»
    happy_r = arc(scr, 24, 200, 340, 5);
    lv_obj_set_pos(happy_l, EYE_L_X + EYE_W / 2 - 12, EYE_CY - 8);
    lv_obj_set_pos(happy_r, EYE_R_X + EYE_W / 2 - 12, EYE_CY - 8);
    frown = arc(scr, 40, 220, 320, 4);
    lv_obj_set_pos(frown, (SCREEN_W - 40) / 2, MOUTH_CY - 4);

    mouth = plain(scr, 26, 6, COLOR_FACE);
    lv_obj_set_style_transform_pivot_x(mouth, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(mouth, lv_pct(50), 0);
    tear = plain(scr, 7, 10, COLOR_TEAR);
    lv_obj_set_pos(tear, EYE_L_X + 2, EYE_Y + EYE_H + 4);

    badge = lv_label_create(scr);
    lv_obj_set_style_text_font(badge, label_font, 0);

    for (int i = 0; i < 3; i++) {
        dots[i] = plain(scr, 7, 7, COLOR_THINK);
        lv_obj_set_pos(dots[i], SCREEN_W / 2 - 18 + i * 14, MOUTH_CY - 3);
    }

    label = lv_label_create(scr);
    lv_obj_set_style_text_font(label, label_font, 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -6);

    countdown = lv_label_create(scr);
    lv_obj_set_style_text_font(countdown, label_font, 0);
    lv_obj_set_style_text_color(countdown, COLOR_TIMER, 0);
    lv_obj_set_style_text_align(countdown, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(countdown, SCREEN_W - 8);
    lv_label_set_long_mode(countdown, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(countdown, "");
    lv_obj_align(countdown, LV_ALIGN_BOTTOM_MID, 0, -4);

    ring_label = lv_label_create(scr);
    lv_obj_set_style_text_font(ring_label, ring_font, 0);
    lv_obj_set_style_text_color(ring_label, COLOR_TIMER, 0);
    lv_obj_set_style_text_align(ring_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(ring_label, SCREEN_W - 8);
    lv_label_set_long_mode(ring_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(ring_label, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_set_hidden(ring_label, true);

    // Смужка Сесії: тьмяна доріжка на всю ширину і яскрава частина, що коротшає.
    session_track = lv_obj_create(scr);
    lv_obj_remove_style_all(session_track);
    lv_obj_set_size(session_track, SCREEN_W, 3);
    lv_obj_set_pos(session_track, 0, 0);
    lv_obj_set_style_bg_color(session_track, COLOR_LISTEN, 0);
    lv_obj_set_style_bg_opa(session_track, LV_OPA_20, 0);
    session_bar = lv_obj_create(scr);
    lv_obj_remove_style_all(session_bar);
    lv_obj_set_size(session_bar, SCREEN_W, 3);
    lv_obj_set_pos(session_bar, 0, 0);
    lv_obj_set_style_bg_color(session_bar, COLOR_LISTEN, 0);
    lv_obj_set_style_bg_opa(session_bar, LV_OPA_COVER, 0);
    lv_obj_set_hidden(session_track, true);
    lv_obj_set_hidden(session_bar, true);

    // Суцільний силует без поділок: заряду пристрій не знає.
    battery = plain(scr, 21, 11, COLOR_TIMER);
    lv_obj_set_style_bg_opa(battery, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(battery, 0, 0);
    lv_obj_set_pos(battery, 10, 11);
    lv_obj_t *body = plain(battery, 18, 11, COLOR_TIMER);
    lv_obj_set_style_radius(body, 2, 0);
    lv_obj_t *tip = plain(battery, 3, 5, COLOR_TIMER);
    lv_obj_set_style_radius(tip, 0, 0);
    lv_obj_set_pos(tip, 18, 3);
    lv_obj_set_hidden(battery, true);

    note = lv_label_create(scr);
    lv_obj_set_style_text_font(note, label_font, 0);
    lv_obj_set_style_text_color(note, COLOR_FACE, 0);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(note, SCREEN_W - 8);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);  // довгий текст біжить
    lv_obj_align(note, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_hidden(note, true);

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
    lv_obj_t *extras[] = {frame, smile, mouth, happy_l, happy_r, frown, tear, badge};
    for (size_t i = 0; i < sizeof(extras) / sizeof(extras[0]); i++) {
        lv_obj_set_hidden(extras[i], true);
    }
    lv_obj_set_hidden(eye_l, false);
    lv_obj_set_hidden(eye_r, false);
    lv_obj_set_size(smile, 44, 44);
    lv_obj_set_pos(smile, (SCREEN_W - 44) / 2, MOUTH_CY - 36);
    lv_arc_set_bg_angles(smile, 40, 140);
    lv_obj_set_style_arc_width(smile, 4, LV_PART_MAIN);
    lv_obj_set_size(mouth, 26, 6);
    lv_obj_set_style_transform_rotation(mouth, 0, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_hidden(dots[i], true);
    }
    lv_obj_set_style_translate_x(eye_l, 0, 0);
    lv_obj_set_style_translate_x(eye_r, 0, 0);
    lv_obj_set_style_translate_y(eye_l, 0, 0);
    lv_obj_set_style_translate_y(eye_r, 0, 0);
    lv_obj_set_pos(eye_l, EYE_L_X, EYE_Y);
    lv_obj_set_pos(eye_r, EYE_R_X, EYE_Y);
    lv_obj_set_size(eye_l, EYE_W, EYE_H);
    lv_obj_set_size(eye_r, EYE_W, EYE_H);
    lv_label_set_text(label, "");
    lv_obj_set_hidden(ring_label, true);
    face_mode = false;
    idle_face = false;
}

// Відлік видно лише на обличчі (спокій, емоція), не поверх Стану чи мітки Дзвінка.
static void update_overlays(void)
{
    bool show = face_mode && lv_obj_is_hidden(ring_label) &&
                lv_label_get_text(countdown)[0] != 0;
    lv_obj_set_hidden(countdown, !show);
    // Смужка Сесії — теж лише на обличчі.
    bool bar = face_mode && session_px > 0;
    lv_obj_set_hidden(session_track, !bar);
    lv_obj_set_hidden(session_bar, !bar);
    if (bar) {
        lv_obj_set_width(session_bar, session_px);
    }
    lv_obj_set_hidden(battery, !(on_battery && face_mode && lv_obj_is_hidden(note)));
}

static void show_badge(const char *text, lv_color_t color)
{
    lv_obj_set_hidden(badge, false);
    lv_label_set_text(badge, text);
    lv_obj_set_style_text_color(badge, color, 0);
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -14, 8);
}

// Рот-прямокутник із заокругленими кінцями, центр у (cx, cy).
static void show_mouth(int32_t w, int32_t h, int32_t cx, int32_t cy, int32_t rotation_01deg)
{
    lv_obj_set_hidden(mouth, false);
    lv_obj_set_size(mouth, w, h);
    lv_obj_set_pos(mouth, cx - w / 2, cy - h / 2);
    lv_obj_set_style_transform_rotation(mouth, rotation_01deg, 0);
}

// Око заданого розміру з центром у центрі ока спокою, зсунуте на (dx, dy).
static void place_eye(lv_obj_t *eye, int32_t base_x, int32_t w, int32_t h, int32_t dx, int32_t dy)
{
    lv_obj_set_size(eye, w, h);
    lv_obj_set_pos(eye, base_x + EYE_W / 2 - w / 2 + dx, EYE_CY - h / 2 + dy);
}

static void show_label(const char *text, lv_color_t color)
{
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -6);
}

static void show_ring_face(void)
{
    ui_show_emotion(UI_EMOTION_SURPRISED);
    lv_obj_set_hidden(ring_label, false);
    update_overlays();
}

void ui_show_idle(void)
{
    if (ring_pending) {
        show_ring_face();
        return;
    }
    ui_show_emotion(asleep ? UI_EMOTION_SLEEPY : UI_EMOTION_NEUTRAL);
    idle_face = true;
}

void ui_set_asleep(bool on)
{
    if (on == asleep) {
        return;
    }
    asleep = on;
    if (idle_face || (on && face_mode && lv_obj_is_hidden(ring_label))) {
        ui_show_idle();
    }
}

void ui_show_emotion(ui_emotion_t emotion)
{
    reset();
    face_mode = true;
    switch (emotion) {
    case UI_EMOTION_NEUTRAL:
    default:
        lv_obj_set_hidden(smile, false);
        // Кліпає приблизно раз на 4 с.
        start_anim(eye_l, set_eye_h, EYE_H, 3, 90, 3000, 3800, true);
        start_anim(eye_r, set_eye_h, EYE_H, 3, 90, 3000, 3800, true);
        break;

    case UI_EMOTION_HAPPY:
        lv_obj_set_hidden(eye_l, true);
        lv_obj_set_hidden(eye_r, true);
        lv_obj_set_hidden(happy_l, false);
        lv_obj_set_hidden(happy_r, false);
        lv_obj_set_hidden(smile, false);
        lv_obj_set_size(smile, 60, 60);
        lv_obj_set_pos(smile, (SCREEN_W - 60) / 2, MOUTH_CY - 50);
        lv_arc_set_bg_angles(smile, 25, 155);
        lv_obj_set_style_arc_width(smile, 5, LV_PART_MAIN);
        break;

    case UI_EMOTION_SAD:
        place_eye(eye_l, EYE_L_X, EYE_W, 22, 0, 3);
        place_eye(eye_r, EYE_R_X, EYE_W, 22, 0, 3);
        lv_obj_set_hidden(frown, false);
        lv_obj_set_hidden(tear, false);
        break;

    case UI_EMOTION_SURPRISED:
        place_eye(eye_l, EYE_L_X, 22, 32, 0, -2);
        place_eye(eye_r, EYE_R_X, 22, 32, 0, -2);
        show_mouth(16, 20, SCREEN_W / 2, MOUTH_CY - 4, 0);
        break;

    case UI_EMOTION_THINKING:
        place_eye(eye_l, EYE_L_X, EYE_W, EYE_H, 6, -7);
        place_eye(eye_r, EYE_R_X, EYE_W, EYE_H, 6, -7);
        show_mouth(18, 5, SCREEN_W / 2 + 10, MOUTH_CY, 0);
        break;

    case UI_EMOTION_SLEEPY:
        place_eye(eye_l, EYE_L_X, 20, 5, 0, 4);
        place_eye(eye_r, EYE_R_X, 20, 5, 0, 4);
        show_mouth(12, 8, SCREEN_W / 2, MOUTH_CY, 0);
        show_badge("z Z", COLOR_SLEEP);
        break;

    case UI_EMOTION_CONFUSED:
        place_eye(eye_r, EYE_R_X, 14, 18, 0, -4);
        show_mouth(24, 5, SCREEN_W / 2, MOUTH_CY, 120);   // перекошений рот, 12°
        show_badge("?", COLOR_THINK);
        break;
    }
    update_overlays();
}

void ui_show_phase(ui_phase_t phase)
{
    reset();
    update_overlays();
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

// ---------------------------------------------------------------- таймери й текст

void ui_set_countdown(const char *text)
{
    lv_label_set_text(countdown, text ? text : "");
    update_overlays();
}

void ui_show_ring(const char *timer_label)
{
    lv_label_set_text(ring_label, timer_label && timer_label[0] ? timer_label : "Таймер");
    ring_pending = true;
    show_ring_face();
}

void ui_clear_ring(void)
{
    ring_pending = false;
}

static void hide_note(lv_timer_t *t)
{
    (void)t;
    lv_obj_set_hidden(note, true);
    update_overlays();
}

void ui_show_text(const char *text)
{
    lv_label_set_text(note, text ? text : "");
    lv_obj_set_hidden(note, false);
    update_overlays();
    if (!note_timer) {
        note_timer = lv_timer_create(hide_note, NOTE_MS, NULL);
        lv_timer_set_auto_delete(note_timer, false);  // після спрацювання лише пауза
    }
    lv_timer_set_repeat_count(note_timer, 1);
    lv_timer_reset(note_timer);
    lv_timer_resume(note_timer);
}

void ui_set_session(int remaining_permille)
{
    int32_t px = remaining_permille <= 0 ? 0 : (SCREEN_W * remaining_permille + 999) / 1000;
    session_px = px > SCREEN_W ? SCREEN_W : px;
    update_overlays();
}

void ui_set_on_battery(bool on)
{
    on_battery = on;
    update_overlays();
}
