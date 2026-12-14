// Екран HomeVoice. Безпечно викликати з будь-якої задачі: LVGL під замком усередині.
#pragma once

#include "esp_err.h"
#include "ui.h"

esp_err_t display_init(void);
void display_show_phase(ui_phase_t phase);
void display_show_idle(void);
void display_show_emotion(ui_emotion_t emotion);
