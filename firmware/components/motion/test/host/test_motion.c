// Сценарії Жартів на рух і Тихих годин.
#include <stdio.h>

#include "motion.h"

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

static motion_t m;
static uint32_t now;
static const motion_conditions_t FREE = {.busy = false, .quiet = false, .online = true};

static motion_decision_t move(motion_conditions_t c) { return motion_on_movement(&m, &c, now); }
static void start(void) { motion_init(&m); now = 5000; }

static void first_motion_jokes(void)
{
    printf("перший рух — Жарт\n");
    start();
    EXPECT(move(FREE), MOTION_JOKE);
}

static void motion_during_joke(void)
{
    printf("рух, поки Жарт звучить — нічого\n");
    start();
    EXPECT(move(FREE), MOTION_JOKE);
    now += 1000;
    EXPECT(move(FREE), MOTION_NOTHING);
    motion_conditions_t quiet = {.quiet = true, .online = true};
    EXPECT(move(quiet), MOTION_NOTHING);          // навіть емоцію не показуємо поверх Жарту
}

static void interval_from_end_of_joke(void)
{
    printf("10 хв від кінця Жарту, що прозвучав\n");
    start();
    move(FREE);
    now += 8000;                                   // Жарт тривав 8 с
    motion_joke_done(&m, true, now);
    now += MOTION_JOKE_INTERVAL_MS - 1;
    EXPECT(move(FREE), MOTION_NOTHING);
    now += 1;
    EXPECT(move(FREE), MOTION_JOKE);
}

static void busy_ignored(void)
{
    printf("Звернення, Сесія чи Дзвінок — нічого, навіть уночі\n");
    start();
    EXPECT(move((motion_conditions_t){.busy = true, .online = true}), MOTION_NOTHING);
    EXPECT(move((motion_conditions_t){.busy = true, .quiet = true, .online = true}), MOTION_NOTHING);
    EXPECT(move((motion_conditions_t){.busy = true}), MOTION_NOTHING);
    EXPECT(move(FREE), MOTION_JOKE);               // зайнятість нічого не зіпсувала
}

static void quiet_and_offline_silent(void)
{
    printf("Тихі години або без Wi-Fi — емоція без звуку, без обмеження частоти\n");
    start();
    EXPECT(move((motion_conditions_t){.quiet = true, .online = true}), MOTION_SILENT);
    EXPECT(move((motion_conditions_t){.quiet = true, .online = true}), MOTION_SILENT);
    EXPECT(move((motion_conditions_t){.online = false}), MOTION_SILENT);
    // Емоція без звуку не рахується як Жарт.
    EXPECT(move(FREE), MOTION_JOKE);
    motion_joke_done(&m, true, now);
    // А в межах 10 хв після Жарту вночі — все одно емоція.
    now += 1000;
    EXPECT(move((motion_conditions_t){.quiet = true, .online = true}), MOTION_SILENT);
    EXPECT(move(FREE), MOTION_NOTHING);
}

static void quiet_but_lit(void)
{
    printf("Тихі години при світлі — Жарт; решта правил без змін\n");
    const motion_conditions_t night_lit = {.quiet = true, .lit = true, .online = true};
    const motion_conditions_t night_dark = {.quiet = true, .online = true};
    const motion_conditions_t day_lit = {.lit = true, .online = true};
    start();
    EXPECT(move((motion_conditions_t){.quiet = true, .lit = true}), MOTION_SILENT);   // без Wi-Fi
    EXPECT(move((motion_conditions_t){.busy = true, .quiet = true, .lit = true, .online = true}),
           MOTION_NOTHING);
    EXPECT(move(night_dark), MOTION_SILENT);       // увійшли в темряві…
    now += 5000;
    EXPECT(move(night_lit), MOTION_JOKE);          // …і ввімкнули світло
    motion_joke_done(&m, true, now);
    now += MOTION_JOKE_INTERVAL_MS - 1;
    EXPECT(move(night_lit), MOTION_NOTHING);       // 10 хв спільні для дня й ночі
    EXPECT(move(day_lit), MOTION_NOTHING);
    now += 1;
    EXPECT(move(day_lit), MOTION_JOKE);
}

static void failure_retry(void)
{
    printf("невдалий Жарт — наступна спроба через 1 хв, а не 10\n");
    start();
    move(FREE);
    now += 2000;
    motion_joke_done(&m, false, now);
    now += MOTION_RETRY_MS - 1;
    EXPECT(move(FREE), MOTION_NOTHING);
    now += 1;
    EXPECT(move(FREE), MOTION_JOKE);
    motion_joke_done(&m, true, now);
    now += MOTION_RETRY_MS;
    EXPECT(move(FREE), MOTION_NOTHING);            // після вдалого — знову 10 хв
}

static void failure_after_success_keeps_interval(void)
{
    printf("невдача не скасовує відлік від останнього вдалого Жарту\n");
    start();
    move(FREE);
    motion_joke_done(&m, true, now);
    now += MOTION_JOKE_INTERVAL_MS;
    move(FREE);
    motion_joke_done(&m, false, now);
    now += MOTION_RETRY_MS;
    EXPECT(move(FREE), MOTION_JOKE);
}

static void clock_wraps(void)
{
    printf("лічильник мілісекунд переповнюється\n");
    motion_init(&m);
    now = 0xFFFFFFFFu - 1000;
    move(FREE);
    motion_joke_done(&m, true, now);
    now += MOTION_JOKE_INTERVAL_MS - 1;            // переповнився
    EXPECT(move(FREE), MOTION_NOTHING);
    now += 1;
    EXPECT(move(FREE), MOTION_JOKE);

    // Момент «можна знову» вже переповнився, а now — ще ні.
    motion_init(&m);
    now = 0xFFFFFFFFu - 1000;
    move(FREE);
    motion_joke_done(&m, true, now);
    now += 500;
    EXPECT(move(FREE), MOTION_NOTHING);
}

static void quiet_hours(void)
{
    printf("Тихі години 23:00–08:00 і без переходу через північ\n");
    int s = 23 * 60, e = 8 * 60;
    EXPECT(motion_is_quiet(22 * 60 + 59, s, e), 0);
    EXPECT(motion_is_quiet(23 * 60, s, e), 1);
    EXPECT(motion_is_quiet(0, s, e), 1);
    EXPECT(motion_is_quiet(3 * 60, s, e), 1);
    EXPECT(motion_is_quiet(7 * 60 + 59, s, e), 1);
    EXPECT(motion_is_quiet(8 * 60, s, e), 0);
    EXPECT(motion_is_quiet(12 * 60, s, e), 0);
    EXPECT(motion_is_quiet(13 * 60, 13 * 60, 15 * 60), 1);   // удень, без переходу
    EXPECT(motion_is_quiet(15 * 60, 13 * 60, 15 * 60), 0);
    EXPECT(motion_is_quiet(12 * 60 + 59, 13 * 60, 15 * 60), 0);
    EXPECT(motion_is_quiet(10 * 60, 9 * 60, 9 * 60), 0);     // межі однакові — Тихих годин немає
}

int main(void)
{
    first_motion_jokes();
    motion_during_joke();
    interval_from_end_of_joke();
    busy_ignored();
    quiet_and_offline_silent();
    quiet_but_lit();
    failure_retry();
    failure_after_success_keeps_interval();
    clock_wraps();
    quiet_hours();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}
