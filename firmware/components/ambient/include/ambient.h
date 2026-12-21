// Освітленість за фоторезистором: світло чи темно, яскравість екрана й Сон. Чиста логіка без
// заліза: напругу читає, а екраном керує прокладка (firmware/main/app.c).
//
// Час — мілісекунди від будь-якої точки відліку; модуль лише порівнює моменти.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Світліше — більша напруга. Заміряно на платі: вечірня лампа — 440–480 мВ. Темряву й межі
// яскравості ще не заміряно.
#define AMBIENT_LIT_MV          300     // вище — «світло»
#define AMBIENT_DARK_MV         200     // нижче — «темно»; між порогами стан не змінюється
#define AMBIENT_DIM_MV          150     // до цієї напруги яскравість найменша
#define AMBIENT_BRIGHT_MV       1500    // від цієї — повна
#define AMBIENT_MIN_BRIGHTNESS  50      // у проміле
#define AMBIENT_MAX_BRIGHTNESS  1000

#define AMBIENT_SAMPLES         16      // відліків в ковзному середньому
#define AMBIENT_SAMPLE_MS       20      // як часто викликати ambient_sample
#define AMBIENT_BRIGHTNESS_STEP 20      // проміле за відлік: уся шкала — за ~1 с
#define AMBIENT_SLEEP_DELAY_MS  10000   // стільки темряви поспіль до Сну

typedef struct {
    // Результат — читати після ambient_sample.
    int mv;            // середня напруга
    bool lit;          // «світло»; після запуску — «темно»
    bool asleep;       // Сон
    int brightness;    // проміле; після запуску — повна
    // Внутрішнє.
    int samples[AMBIENT_SAMPLES];
    int count;
    int next;
    uint32_t dark_since;
} ambient_t;

void ambient_init(ambient_t *a, uint32_t now);

// Новий відлік датчика. busy — Звернення, відкрита Сесія або Дзвінок: Сну тоді немає, але
// темрява далі рахується, тож після них Сон повертається одразу.
void ambient_sample(ambient_t *a, int mv, bool busy, uint32_t now);

#ifdef __cplusplus
}
#endif
