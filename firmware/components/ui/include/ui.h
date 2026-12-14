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

// Емоція (Emotion у глосарії): одне з фіксованого набору облич, яке обирає модель
// через show_emotion. Порядок збігається з enum у function_declarations.json.
typedef enum {
    UI_EMOTION_NEUTRAL,
    UI_EMOTION_HAPPY,
    UI_EMOTION_SAD,
    UI_EMOTION_SURPRISED,
    UI_EMOTION_THINKING,
    UI_EMOTION_SLEEPY,
    UI_EMOTION_CONFUSED,
    UI_EMOTION_COUNT,
} ui_emotion_t;

// Будує екран. ttf — шрифт з кирилицею (Montserrat SemiBold); якщо NULL,
// підписи будуть шрифтом LVGL за замовчуванням (без кирилиці).
void ui_init(const void *ttf_data, size_t ttf_size);

// Спокій: емоція neutral, без підпису.
void ui_show_idle(void);

// Обличчя з емоцією, без підпису.
void ui_show_emotion(ui_emotion_t emotion);

void ui_show_phase(ui_phase_t phase);

#ifdef __cplusplus
}
#endif
