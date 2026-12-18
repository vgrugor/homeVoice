// Таймери й Дзвінки таймерів. Чиста логіка, як машина станів Звернення: на вхід — команди
// (поставити, перелічити, скасувати) і події (годинник, «програвач дограв», Звернення,
// «пристрій зайнятий»), на вихід — дії, які виконує решта прошивки. Без заліза й FreeRTOS,
// тож тести збирають цей файл на комп'ютері.
//
// Сам звук Оголошення модуль не тримає: він лише просить його озвучити (TIMERS_ACT_SYNTHESIZE),
// дізнається, чи вдалося (timers_announcement_done), і каже, коли звук програти чи звільнити.
//
// Час — мілісекунди від будь-якої точки відліку; модуль лише порівнює моменти.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TIMERS_MAX            5
#define TIMERS_MAX_SECONDS    86400    // 24 год
#define TIMERS_RING_REPEATS   3        // «сигнал → Оголошення → пауза» стільки разів
#define TIMERS_RING_PAUSE_MS  60000
#define TIMERS_LABEL_LEN      32

// ---------------------------------------------------------------- дії

typedef enum {
    TIMERS_ACT_SYNTHESIZE,          // .id, .text: озвучити Оголошення (відповідь — timers_announcement_done)
    TIMERS_ACT_DISCARD,             // .id: звук Оголошення більше не потрібен
    TIMERS_ACT_SHOW_RING,           // .text: мітка Таймера, що дзвонить
    TIMERS_ACT_PLAY_SIGNAL,         // сигнал Дзвінка
    TIMERS_ACT_PLAY_ANNOUNCEMENT,   // .id: озвучене Оголошення
    TIMERS_ACT_PLAY_FALLBACK,       // «Пора, роби!» — Оголошення немає
} timers_action_type_t;

typedef struct {
    timers_action_type_t type;
    int id;
    const char *text;   // дійсне лише під час виклику
} timers_action_t;

typedef void (*timers_action_cb_t)(void *ctx, const timers_action_t *action);

// ---------------------------------------------------------------- події

typedef enum {
    TIMERS_EV_PLAYBACK_DONE,  // те, що модуль попросив програти, дограло
    TIMERS_EV_UTTERANCE,      // почалося Звернення: зупинити поточний Дзвінок
    TIMERS_EV_BUSY,           // пристрій зайнятий Зверненням: новий Дзвінок не починати
    TIMERS_EV_IDLE,           // пристрій у спокої: можна дзвонити
} timers_event_t;

// ---------------------------------------------------------------- стан

typedef enum {
    TIMERS_ANN_PENDING,   // ще озвучується
    TIMERS_ANN_READY,
    TIMERS_ANN_FAILED,
} timers_ann_t;

typedef struct {
    int id;
    char label[TIMERS_LABEL_LEN];
    uint32_t due;          // коли спливає
    timers_ann_t ann;
} timers_timer_t;

typedef enum {
    TIMERS_RING_NONE,
    TIMERS_RING_SIGNAL,        // грає сигнал
    TIMERS_RING_ANNOUNCEMENT,  // грає Оголошення або «Пора, роби!»
    TIMERS_RING_PAUSE,         // пауза між повторами
} timers_ring_step_t;

typedef struct {
    timers_action_cb_t on_action;
    void *ctx;
    int next_id;
    timers_timer_t active[TIMERS_MAX];    // ще не сплили
    int active_count;
    timers_timer_t queue[TIMERS_MAX];     // сплили й чекають Дзвінка; queue[0] — поточний
    int queue_count;
    timers_ring_step_t step;
    int repeat;            // 1..TIMERS_RING_REPEATS
    uint32_t pause_until;
    bool busy;
} timers_t;

void timers_init(timers_t *t, timers_action_cb_t on_action, void *ctx);

typedef enum {
    TIMERS_OK,
    TIMERS_ERR_FULL,    // уже TIMERS_MAX Таймерів
    TIMERS_ERR_RANGE,   // seconds поза 1..TIMERS_MAX_SECONDS
} timers_result_t;

// Поставити Таймер. Порожнє announcement — Оголошення не буде, лише «Пора, роби!».
timers_result_t timers_set(timers_t *t, uint32_t now, int seconds, const char *label,
                           const char *announcement, int *id_out);

typedef struct {
    int id;
    const char *label;
    int remaining_seconds;
} timers_info_t;

// Активні Таймери за часом спрацювання (спершу найближчий). Повертає кількість.
int timers_list(const timers_t *t, uint32_t now, timers_info_t *out, int max);

// Скасувати Таймер (зокрема той, що дзвонить чи чекає Дзвінка). false — немає такого id.
bool timers_cancel(timers_t *t, int id);

// Озвучення Оголошення закінчилось. false — Таймера вже немає, звук треба звільнити самому.
bool timers_announcement_done(timers_t *t, int id, bool ok);

void timers_handle(timers_t *t, timers_event_t e, uint32_t now);
void timers_tick(timers_t *t, uint32_t now);

#ifdef __cplusplus
}
#endif
