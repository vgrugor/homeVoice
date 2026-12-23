// Сценарії Нахилу Голови: таблиця обставин, затримка, плавний рух, імпульси, датчик руху.
#include <stdio.h>
#include <stdlib.h>

#include "head.h"

static int failures;
static int checks;

#define EXPECT(got, want)                                                         \
    do {                                                                          \
        checks++;                                                                 \
        if ((got) != (want)) {                                                    \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d: %s = %d, а чекали %d\n", __FILE__, __LINE__, \
                   #got, (int)(got), (int)(want));                                \
        }                                                                         \
    } while (0)

#define LIMIT 200   // дозволені межі зі spec.md: ±20°
// Найбільший крок кута за виклик: 36° за 500 мс, посередині руху в 1,5 раза швидше за середнє.
#define MAX_STEP 24

static head_t h;
static uint32_t now;

static const head_input_t IDLE = {.lit = true};
static const head_input_t ASLEEP = {.asleep = true};
static const head_input_t BUSY = {.busy = true, .lit = true};

// Тримати обставини ms мілісекунд; кут весь час у межах і без стрибків.
static void hold(head_input_t in, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += HEAD_TICK_MS) {
        int prev = h.angle;
        now += HEAD_TICK_MS;
        head_tick(&h, &in, now);
        EXPECT(abs(h.angle) <= LIMIT, 1);
        EXPECT(abs(h.angle - prev) <= MAX_STEP, 1);
    }
}

// Після запуску Голова стоїть прямо й мовчить.
static void start(void)
{
    now = 5000;
    head_init(&h, now);
    hold(IDLE, 10000);
}

static head_pose_t settled(head_input_t in)
{
    start();
    hold(in, 5000);
    return h.pose;
}

static void after_boot(void)
{
    printf("запуск: прямо, імпульси на час руху, потім тиша\n");
    now = 5000;
    head_init(&h, now);
    EXPECT(h.pose, HEAD_LEVEL);
    EXPECT(h.pulse, 1);
    EXPECT(h.ignore_motion, 1);
    hold(IDLE, HEAD_LOWER_MS);
    EXPECT(h.pulse, 1);
    hold(IDLE, HEAD_PULSE_TAIL_MS);
    EXPECT(h.pulse, 0);
    EXPECT(h.angle, HEAD_LEVEL_ANGLE);
}

static void table(void)
{
    printf("таблиця Нахилів і порядок рядків\n");
    EXPECT(settled(IDLE), HEAD_LEVEL);
    EXPECT(settled(BUSY), HEAD_UP);
    EXPECT(settled((head_input_t){.speaking = true}), HEAD_UP);
    EXPECT(settled((head_input_t){.surprised = true, .lit = true}), HEAD_UP);
    EXPECT(settled(ASLEEP), HEAD_DOWN);
    // Угору сильніше за Сон.
    EXPECT(settled((head_input_t){.busy = true, .asleep = true}), HEAD_UP);
    EXPECT(settled((head_input_t){.speaking = true, .asleep = true}), HEAD_UP);
    EXPECT(settled((head_input_t){.surprised = true, .asleep = true}), HEAD_UP);
}

static void dark_quiet_hours(void)
{
    printf("темрява в Тихі години: здивування Голову не рухає, розмова рухає\n");
    EXPECT(settled((head_input_t){.surprised = true, .quiet = true}), HEAD_LEVEL);
    EXPECT(settled((head_input_t){.surprised = true, .quiet = true, .asleep = true}), HEAD_DOWN);
    EXPECT(settled((head_input_t){.surprised = true, .quiet = true, .lit = true}), HEAD_UP);
    EXPECT(settled((head_input_t){.busy = true, .quiet = true}), HEAD_UP);
    // Уже спить: рух у кімнаті не вмикає навіть імпульсів.
    start();
    hold(ASLEEP, 10000);
    hold((head_input_t){.surprised = true, .quiet = true, .asleep = true}, 3000);
    EXPECT(h.pulse, 0);
    EXPECT(h.angle, HEAD_DOWN_ANGLE);
}

static void raises_at_once(void)
{
    printf("угору — одразу і за 0,5 с, навіть зі Сну\n");
    start();
    hold(ASLEEP, 10000);
    EXPECT(h.angle, HEAD_DOWN_ANGLE);
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.pose, HEAD_UP);
    EXPECT(h.pulse, 1);
    hold(BUSY, HEAD_RAISE_MS);
    EXPECT(h.angle, HEAD_UP_ANGLE);
}

static void lowers_after_delay(void)
{
    printf("прямо й униз — лише після 1 с\n");
    start();
    hold(BUSY, 5000);
    hold(IDLE, HEAD_LOWER_DELAY_MS);
    EXPECT(h.pose, HEAD_UP);
    hold(IDLE, HEAD_TICK_MS);
    EXPECT(h.pose, HEAD_LEVEL);
    hold(IDLE, HEAD_LOWER_MS);
    EXPECT(h.angle, HEAD_LEVEL_ANGLE);
}

static void short_gap(void)
{
    printf("коротка пауза між подіями Голову не опускає, відлік щоразу новий\n");
    start();
    hold(BUSY, 5000);
    for (int i = 0; i < 5; i++) {
        hold(IDLE, HEAD_LOWER_DELAY_MS - HEAD_TICK_MS);
        hold(BUSY, HEAD_TICK_MS);
        EXPECT(h.pose, HEAD_UP);
        EXPECT(h.pulse, 0);
    }
    // Між Сесією і Сном мить спокою: одразу вниз, без зупинки прямо.
    hold(IDLE, 500);
    hold(ASLEEP, HEAD_LOWER_DELAY_MS + HEAD_TICK_MS);
    EXPECT(h.pose, HEAD_DOWN);
}

static void smooth(void)
{
    printf("розгін і гальмування: краї повільні, середина швидка\n");
    start();
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.angle, 0);
    hold(BUSY, HEAD_TICK_MS);
    int first = h.angle;
    hold(BUSY, HEAD_RAISE_MS / 2 - 2 * HEAD_TICK_MS);
    int before = h.angle;
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.angle - before > 3 * first, 1);
    EXPECT(abs(h.angle - HEAD_UP_ANGLE / 2) <= MAX_STEP, 1);
}

static void retarget(void)
{
    printf("нова ціль посеред руху: далі з поточного кута\n");
    start();
    hold(BUSY, 5000);
    hold(ASLEEP, HEAD_LOWER_DELAY_MS + HEAD_LOWER_MS / 2);
    int mid = h.angle;
    EXPECT(mid < HEAD_UP_ANGLE && mid > HEAD_DOWN_ANGLE, 1);
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.pose, HEAD_UP);
    EXPECT(h.angle, mid);
    hold(BUSY, HEAD_RAISE_MS);
    EXPECT(h.angle, HEAD_UP_ANGLE);
}

static void own_movement(void)
{
    printf("датчик руху не враховується під час власного руху й 3 с після\n");
    start();
    EXPECT(h.ignore_motion, 0);
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.ignore_motion, 1);
    hold(BUSY, HEAD_RAISE_MS + HEAD_IGNORE_MOTION_MS - HEAD_TICK_MS);
    EXPECT(h.ignore_motion, 1);
    hold(BUSY, HEAD_TICK_MS);
    EXPECT(h.ignore_motion, 0);
}

static void clock_wraps(void)
{
    printf("лічильник мілісекунд переповнюється посеред руху й у спокої\n");
    now = 0xFFFFFFFFu - 5000;
    head_init(&h, now);
    hold(IDLE, 4800);
    hold(BUSY, HEAD_TICK_MS + HEAD_RAISE_MS);
    EXPECT(now < 5000, 1);
    EXPECT(h.angle, HEAD_UP_ANGLE);
    hold(BUSY, 5000);
    EXPECT(h.pulse, 0);
    // Рівно через оберт лічильника після останньої зупинки прапорці не вмикаються.
    now = h.stopped;
    head_tick(&h, &BUSY, now);
    EXPECT(h.pulse, 0);
    EXPECT(h.ignore_motion, 0);
}

int main(void)
{
    after_boot();
    table();
    dark_quiet_hours();
    raises_at_once();
    lowers_after_delay();
    short_gap();
    smooth();
    retarget();
    own_movement();
    clock_wraps();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}
