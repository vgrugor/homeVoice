// Інтерфейс HomeVoice на екрані 160×128: обличчя Alexa, Стан і підпис.
// Лише LVGL, без заліза; викликати з потоку, що володіє LVGL.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Стан (Phase у глосарії): що пристрій робить зараз. Не є Емоцією.
typedef enum {
    UI_PHASE_LISTENING,  // «слухаю»
    UI_PHASE_THINKING,   // «думаю»
    UI_PHASE_SPEAKING,   // «говорю»
} ui_phase_t;

// Будує екран. ttf — шрифт з кирилицею (Montserrat SemiBold); якщо NULL,
// підписи будуть шрифтом LVGL за замовчуванням (без кирилиці).
void ui_init(const void *ttf_data, size_t ttf_size);

// Спокій: емоція neutral, без підпису.
void ui_show_idle(void);

void ui_show_phase(ui_phase_t phase);

#ifdef __cplusplus
}
#endif
