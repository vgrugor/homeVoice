// Симулятор екрана HomeVoice.
//
//   display_sim               — вікно 160×128 (збільшене втричі): емоції й Стани щодві секунди;
//   display_sim --shots DIR   — без вікна: знімки кожного Стану в DIR/*.ppm.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl.h"
#include "ui.h"

#define W 160
#define H 128

static void *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "Не відкривається шрифт: %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc((size_t)n);
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return buf;
}

// ---------------------------------------------------------------- знімки без вікна

static uint32_t fake_ms;
static uint32_t fake_tick(void) { return fake_ms; }

static void flush_nothing(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    (void)px;
    lv_display_flush_ready(d);
}

static void advance(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        fake_ms += 10;
        lv_timer_handler();
    }
}

static int save_ppm(const char *dir, const char *name)
{
    lv_draw_buf_t *snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        fprintf(stderr, "Не вдалося зняти екран\n");
        return 1;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        lv_draw_buf_destroy(snap);
        return 1;
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++) {
        const uint8_t *row = snap->data + (size_t)y * snap->header.stride;
        for (int x = 0; x < W; x++) {
            // У LVGL RGB888 лежить як B, G, R.
            uint8_t px[3] = {row[x * 3 + 2], row[x * 3 + 1], row[x * 3]};
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
    lv_draw_buf_destroy(snap);
    printf("%s\n", path);
    return 0;
}

static int shots(const char *dir, const void *ttf, size_t ttf_size)
{
    lv_tick_set_cb(fake_tick);
    lv_display_t *disp = lv_display_create(W, H);
    static uint16_t buf[W * H];
    lv_display_set_buffers(disp, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, flush_nothing);

    ui_init(ttf, ttf_size);
    int err = 0;

    static const char *emotions[UI_EMOTION_COUNT] = {
        "emotion-neutral", "emotion-happy", "emotion-sad", "emotion-surprised",
        "emotion-thinking", "emotion-sleepy", "emotion-confused",
    };
    for (int e = 0; e < UI_EMOTION_COUNT; e++) {
        ui_show_emotion((ui_emotion_t)e);
        advance(100);
        err |= save_ppm(dir, emotions[e]);
    }

    // Момент анімації обрано так, щоб рамка, крапки й рот були добре видні.
    ui_show_phase(UI_PHASE_LISTENING);
    advance(600);
    err |= save_ppm(dir, "phase-listening");

    ui_show_phase(UI_PHASE_THINKING);
    advance(500);
    err |= save_ppm(dir, "phase-thinking");

    ui_show_phase(UI_PHASE_SPEAKING);
    advance(160);
    err |= save_ppm(dir, "phase-speaking");

    // Сесія відкрита, лишилось ~60 %.
    ui_show_idle();
    ui_set_session(600);
    advance(100);
    err |= save_ppm(dir, "session-bar");
    ui_set_session(0);

    // Таймери (другий зріз).
    ui_show_idle();
    ui_set_countdown("чай 04:59");
    advance(100);
    err |= save_ppm(dir, "timer-countdown");
    // Будильник (четвертий зріз): найближчий показано часом доби, а не відліком.
    ui_set_countdown("підйом 07:30");
    advance(100);
    err |= save_ppm(dir, "alarm-countdown");
    ui_show_ring("Пельмені");
    advance(100);
    err |= save_ppm(dir, "timer-ring");
    // Сон (сьомий зріз): Дзвінок він не перебиває, а спокій після нього — сонний.
    ui_set_asleep(true);
    advance(100);
    err |= save_ppm(dir, "asleep-ring");
    // Жарт на рух мітку не стирає: вона повертається, доки не було Звернення.
    ui_show_phase(UI_PHASE_SPEAKING);
    advance(100);
    ui_show_idle();
    advance(100);
    err |= save_ppm(dir, "ring-after-joke");
    ui_clear_ring();
    ui_show_idle();
    advance(100);
    err |= save_ppm(dir, "asleep-countdown");
    ui_set_countdown(NULL);
    advance(100);
    err |= save_ppm(dir, "asleep");
    ui_set_asleep(false);
    advance(100);
    err |= save_ppm(dir, "awake");
    ui_show_phase(UI_PHASE_SPEAKING);
    ui_show_text("14 + 39 = 53");
    advance(160);
    err |= save_ppm(dir, "show-text");
    advance(10000);
    err |= save_ppm(dir, "show-text-gone");
    // Без Мережі (восьмий зріз): значок на обличчі, уві Сні й під час Дзвінка, але не поверх Стану
    // чи тексту; після них він повертається.
    ui_set_on_battery(true);
    advance(100);
    err |= save_ppm(dir, "battery-speaking");
    ui_show_idle();
    ui_set_session(600);
    advance(100);
    err |= save_ppm(dir, "battery");
    ui_show_text("14 + 39 = 53");
    advance(100);
    err |= save_ppm(dir, "battery-text");
    advance(10000);
    ui_set_session(0);
    ui_set_asleep(true);
    advance(100);
    err |= save_ppm(dir, "battery-asleep");
    ui_show_ring("Пельмені");
    advance(100);
    err |= save_ppm(dir, "battery-ring");
    ui_clear_ring();
    ui_set_asleep(false);
    ui_show_idle();
    ui_set_on_battery(false);
    advance(100);
    err |= save_ppm(dir, "battery-gone");
    return err;
}

// ---------------------------------------------------------------- вікно

static uint32_t real_tick(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static int window(const void *ttf, size_t ttf_size)
{
    lv_tick_set_cb(real_tick);
    lv_display_t *disp = lv_sdl_window_create(W, H);
    lv_sdl_window_set_zoom(disp, 3);
    ui_init(ttf, ttf_size);

    int step = 0;
    uint32_t next = real_tick() + 2000;
    for (;;) {
        uint32_t wait = lv_timer_handler();
        if ((int32_t)(real_tick() - next) >= 0) {
            // Спершу всі емоції, потім три Стани.
            step = (step + 1) % (UI_EMOTION_COUNT + 3);
            if (step < UI_EMOTION_COUNT) {
                ui_show_emotion((ui_emotion_t)step);
            } else {
                ui_show_phase((ui_phase_t)(step - UI_EMOTION_COUNT));
            }
            next += 2000;
        }
        struct timespec ts = {0, (long)(wait < 5 ? wait : 5) * 1000000L};
        nanosleep(&ts, NULL);
    }
    return 0;
}

int main(int argc, char **argv)
{
    lv_init();
    size_t ttf_size = 0;
    void *ttf = read_file(FONT_PATH, &ttf_size);
    if (argc == 3 && strcmp(argv[1], "--shots") == 0) {
        return shots(argv[2], ttf, ttf_size);
    }
    return window(ttf, ttf_size);
}
