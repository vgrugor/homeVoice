// Нахил Голови: куди вона дивиться за обставинами і як плавно туди доходить. Чиста логіка без
// заліза: обставини збирає, а приводом керує прокладка (firmware/main/app.c).
//
// Час — мілісекунди від будь-якої точки відліку; модуль лише порівнює моменти.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Кути — у десятих градуса, вгору — додатні. Початкові значення, уточнити на корпусі.
#define HEAD_UP_ANGLE     180
#define HEAD_LEVEL_ANGLE  0
#define HEAD_DOWN_ANGLE   (-180)

#define HEAD_TICK_MS          20     // як часто викликати head_tick
#define HEAD_RAISE_MS         500    // рух угору: найкоротше «Слухаю» — 0,4 с і ще 0,12 с хвоста динаміка
#define HEAD_LOWER_MS         1500   // рух прямо чи вниз
#define HEAD_LOWER_DELAY_MS   1000   // стільки має триматися новий Нахил, якщо він не вгору
#define HEAD_PULSE_TAIL_MS    300    // імпульси після кінця руху: привід доходить до кута
#define HEAD_IGNORE_MOTION_MS 3000   // після власного руху не зважати на датчик руху

typedef enum { HEAD_DOWN, HEAD_LEVEL, HEAD_UP } head_pose_t;

// Обставини на цю мить.
typedef struct {
    bool busy;        // Звернення, відкрита Сесія або Дзвінок
    bool speaking;    // Жарт на рух (зокрема поки готується) або Повідомлення про Мережу
    bool surprised;   // здивоване обличчя без звуку
    bool asleep;      // Сон
    bool quiet;       // Тихі години або невідомий час
    bool lit;         // Освітленість: «світло»
} head_input_t;

typedef struct {
    // Результат — читати після head_tick.
    head_pose_t pose;     // куди йде або де стоїть
    int angle;            // який кут задати приводу зараз
    bool pulse;           // чи подавати імпульси: після руху привід мовчить
    bool ignore_motion;   // Голова рухається або щойно рухалася: датчик руху бачить її саму
    // Внутрішнє.
    bool moving;
    int from;
    uint32_t started;
    uint32_t duration;
    uint32_t stopped;
    head_pose_t wanted;
    uint32_t wanted_since;
} head_t;

// Після запуску Голова йде прямо. Справжнього кута пристрій не знає, тож імпульси подаються
// стільки, скільки триває повільний рух.
void head_init(head_t *h, uint32_t now);

void head_tick(head_t *h, const head_input_t *in, uint32_t now);

#ifdef __cplusplus
}
#endif
