// Інтерфейс HomeVoice на екрані 160×128: обличчя Alexa, Стан і підпис.
// Лише LVGL, без заліза; викликати з потоку, що володіє LVGL.
#pragma once

#include <stdbool.h>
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

// Спокій: обличчя neutral, а уві Сні — sleepy; без підпису. Якщо є мітка Дзвінка, на яку ще не
// відреагували (ui_clear_ring), — вона замість спокою.
void ui_show_idle(void);

// Сон (Asleep у глосарії): яке обличчя має спокій. Засинаючи, замінює й Емоцію, що лишилася на
// екрані; Стан і Дзвінок не чіпає.
void ui_set_asleep(bool asleep);

// Обличчя з емоцією, без підпису.
void ui_show_emotion(ui_emotion_t emotion);

void ui_show_phase(ui_phase_t phase);

// Відлік найближчого Таймера внизу екрана спокою, напр. «чай 04:59». NULL або "" — сховати.
// Видно лише на обличчі, не поверх Стану.
void ui_set_countdown(const char *text);

// Дзвінок таймера: здивоване обличчя й велика мітка. Стан чи Емоція
// перекривають її лише на час: спокій повертає мітку, доки не викликано ui_clear_ring.
void ui_show_ring(const char *timer_label);

// Людина звернулася до пристрою: мітка більше не потрібна. Сам екран не змінює.
void ui_clear_ring(void);

// Смужка вгорі: Сесія відкрита, і скільки лишилось до її закриття, у проміле (1000 — щойно
// відкрита або щойно була розмова). 0 або менше — Сесії немає, смужку сховати. Видно лише на обличчі.
void ui_set_session(int remaining_permille);

// Мережі немає, пристрій працює від акумуляторів: значок батареї вгорі ліворуч. Рівня заряду він
// не показує. Видно лише на обличчі, а текст ui_show_text його заступає.
void ui_set_on_battery(bool on);

// Короткий текст угорі екрана на ~10 с поверх будь-чого (функція show_text).
void ui_show_text(const char *text);

#ifdef __cplusplus
}
#endif
