// Жарти на рух і Тихі години. Чиста логіка без заліза: модуль лише вирішує, що робити
// з рухом, а грає Жарт і показує емоцію прокладка (firmware/main/app.c).
//
// Час — мілісекунди від будь-якої точки відліку; модуль лише порівнює моменти.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOTION_JOKE_INTERVAL_MS 600000   // 10 хв від кінця останнього Жарту, що прозвучав
#define MOTION_RETRY_MS         60000    // після невдалої спроби
#define MOTION_SILENT_MS        3000     // скільки показувати емоцію без звуку

// Обставини в момент руху — їх знає прокладка.
typedef struct {
    bool busy;         // Звернення, Сесія відкрита або грає Дзвінок таймера
    bool quiet;        // Тихі години або час ще невідомий
    bool lit;          // у кімнаті світло (components/ambient)
    bool online;       // є Wi-Fi
} motion_conditions_t;

typedef enum {
    MOTION_NOTHING,    // ігнорувати рух
    MOTION_JOKE,       // почати Жарт; потім обов'язково motion_joke_done
    MOTION_SILENT,     // емоція surprised на MOTION_SILENT_MS, без звуку
} motion_decision_t;

typedef struct {
    bool joking;
    bool joked_before;
    uint32_t last_joke_end;
    bool retry_wait;
    uint32_t retry_after;
} motion_t;

void motion_init(motion_t *m);

// Що робити з рухом. Порядок правил:
// 1) Жарт уже звучить, або зайнято — нічого;
// 2) Тихі години (чи час невідомий) у темряві або немає Wi-Fi — емоція без звуку (без обмеження частоти);
// 3) не минуло 10 хв від останнього Жарту або 1 хв від невдалої спроби — нічого;
// 4) інакше — Жарт.
motion_decision_t motion_on_movement(motion_t *m, const motion_conditions_t *c, uint32_t now);

// Жарт закінчився. ok — прозвучав (відлік 10 хв від цього моменту); інакше прокладка показує
// емоцію без звуку, а наступна спроба — не раніше ніж через MOTION_RETRY_MS.
void motion_joke_done(motion_t *m, bool ok, uint32_t now);

// Чи хвилина доби minute (0..1439) потрапляє в Тихі години [start, end). Межі можуть
// переходити через північ (23:00–08:00); start == end — Тихих годин немає.
bool motion_is_quiet(int minute, int start, int end);

#ifdef __cplusplus
}
#endif
