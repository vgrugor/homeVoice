// Таймери, Будильники й Дзвінки таймерів. Чиста логіка, як машина станів Звернення: на вхід — команди
// (поставити, перелічити, скасувати) і події (годинник, «програвач дограв», Звернення,
// «пристрій зайнятий»), на вихід — дії, які виконує решта прошивки. Без заліза й FreeRTOS,
// тож тести збирають цей файл на комп'ютері.
//
// Сам звук Оголошення модуль не тримає: він лише просить його озвучити (TIMERS_ACT_SYNTHESIZE),
// дізнається, чи вдалося (timers_announcement_done), і каже, коли звук програти чи звільнити.
//
// Час — мілісекунди від будь-якої точки відліку; модуль лише порівнює моменти. Будильник теж
// ставиться на момент цього годинника: перерахунок із місцевого часу (і назад) робить прошивка.
// Моменти мають бути ближчими за ~24 доби (uint32 мілісекунд), тож межа в 24 год — із запасом.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TIMERS_MAX            5
#define TIMERS_MAX_ALARMS     5        // окремо від Таймерів
#define TIMERS_CAPACITY       (TIMERS_MAX + TIMERS_MAX_ALARMS)
#define TIMERS_MAX_SECONDS    86400    // 24 год
#define TIMERS_ALARM_MAX_MS   (86400u * 1000u)  // Будильник — не далі ніж за 24 год
#define TIMERS_ALARM_LATE_MS  (30u * 60u * 1000u)  // пропущений, поки вимкнено, ще дзвонить
#define TIMERS_RING_REPEATS   3        // «сигнал → Оголошення → пауза» стільки разів
#define TIMERS_ALARM_RING_REPEATS 5    // те саме для Будильника
#define TIMERS_RING_PAUSE_MS  60000
#define TIMERS_LABEL_LEN      32

// ---------------------------------------------------------------- дії

typedef enum {
    TIMERS_ACT_SYNTHESIZE,          // .id, .text: озвучити Оголошення (відповідь — timers_announcement_done)
    TIMERS_ACT_DISCARD,             // .id: звук Оголошення більше не потрібен
    TIMERS_ACT_SHOW_RING,           // .text: мітка Таймера чи Будильника, що дзвонить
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

typedef enum {
    TIMERS_KIND_TIMER,
    TIMERS_KIND_ALARM,
} timers_kind_t;

typedef struct {
    int id;
    timers_kind_t kind;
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
    timers_timer_t active[TIMERS_CAPACITY];  // ще не сплили (або сплили, а черга повна)
    int active_count;
    timers_timer_t queue[TIMERS_CAPACITY];   // сплили й чекають Дзвінка; queue[0] — поточний
    int queue_count;
    timers_ring_step_t step;
    int repeat;            // 1..повторів поточного Дзвінка
    uint32_t pause_until;
    bool busy;
} timers_t;

void timers_init(timers_t *t, timers_action_cb_t on_action, void *ctx);

typedef enum {
    TIMERS_OK,
    TIMERS_ERR_FULL,    // уже TIMERS_MAX Таймерів (TIMERS_MAX_ALARMS Будильників)
    TIMERS_ERR_RANGE,   // seconds поза 1..TIMERS_MAX_SECONDS; момент Будильника не за (зараз, +24 год]
    TIMERS_ERR_ID,      // відновлення: id не додатний або вже зайнятий
    TIMERS_ERR_EXPIRED, // відновлення: час настав давніше TIMERS_ALARM_LATE_MS — відкинуто
} timers_result_t;

// Поставити Таймер. Порожнє announcement — Оголошення не буде, лише «Пора, роби!».
timers_result_t timers_set(timers_t *t, uint32_t now, int seconds, const char *label,
                           const char *announcement, int *id_out);

// Поставити Будильник на момент at (годинник модуля). Дзвонить TIMERS_ALARM_RING_REPEATS разів.
timers_result_t timers_set_alarm(timers_t *t, uint32_t now, uint32_t at, const char *label,
                                 const char *announcement, int *id_out);

// Відновити Будильник після перезавантаження з його id (наступні id будуть більші). Час у
// майбутньому — як timers_set_alarm; настав не давніше TIMERS_ALARM_LATE_MS — одразу в чергу
// Дзвінків; давніше — TIMERS_ERR_EXPIRED, нічого не змінюється, крім лічильника id.
timers_result_t timers_restore_alarm(timers_t *t, uint32_t now, int id, uint32_t at,
                                     const char *label, const char *announcement);

// Не роздавати id до max_used включно: на старті їх уже мають записи, що чекають відновлення.
void timers_reserve_ids(timers_t *t, int max_used);

typedef struct {
    int id;
    timers_kind_t kind;
    const char *label;
    uint32_t due;            // момент спрацювання (для Будильника — його час)
    int remaining_seconds;
} timers_info_t;

// Поставлені Таймери й Будильники за моментом спрацювання (спершу найближчий; якщо max замало —
// найближчі max). Ті, що вже дзвонять чи чекають Дзвінка, сюди не входять. Повертає кількість.
int timers_list(const timers_t *t, uint32_t now, timers_info_t *out, int max);

// Скасувати Таймер чи Будильник (зокрема той, що дзвонить чи чекає Дзвінка). false — немає такого id.
bool timers_cancel(timers_t *t, int id);

// Озвучення Оголошення закінчилось. false — Таймера (Будильника) вже немає, звук треба звільнити самому.
bool timers_announcement_done(timers_t *t, int id, bool ok);

void timers_handle(timers_t *t, timers_event_t e, uint32_t now);
void timers_tick(timers_t *t, uint32_t now);

// Скопіювати мітку чи Оголошення в буфер size байтів, як strlcpy, але обрізати лише між символами
// UTF-8: неповну літеру в кінці (обрізану тут чи вже збережену такою) відкинути. src NULL — "".
void timers_copy_text(char *dst, const char *src, size_t size);

#ifdef __cplusplus
}
#endif
