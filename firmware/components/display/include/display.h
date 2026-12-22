// Екран HomeVoice. Безпечно викликати з будь-якої задачі: LVGL під замком усередині.
#pragma once

#include "esp_err.h"
#include "ui.h"

esp_err_t display_init(void);
void display_show_phase(ui_phase_t phase);
void display_show_idle(void);
void display_show_emotion(ui_emotion_t emotion);
void display_set_countdown(const char *text);
void display_show_ring(const char *timer_label);
void display_clear_ring(void);
void display_show_text(const char *text);
void display_set_session(int remaining_permille);
void display_set_asleep(bool asleep);
void display_set_on_battery(bool on);
// Яскравість підсвітки у проміле. Діє, коли LED екрана підключено через транзистор до
// PIN_BACKLIGHT; з LED на 3V3 екран завжди світить на повну.
void display_set_brightness(int permille);
