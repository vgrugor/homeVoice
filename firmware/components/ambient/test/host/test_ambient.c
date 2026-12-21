// Сценарії Освітленості: пороги, яскравість, Сон.
#include <stdio.h>

#include "ambient.h"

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

static ambient_t a;
static uint32_t now;

static void start(void) { now = 5000; ambient_init(&a, now); }

// Тримати напругу ms мілісекунд.
static void hold(int mv, bool busy, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += AMBIENT_SAMPLE_MS) {
        now += AMBIENT_SAMPLE_MS;
        ambient_sample(&a, mv, busy, now);
    }
}

static void thresholds(void)
{
    printf("два пороги, між ними — попередній стан\n");
    start();
    EXPECT(a.lit, 0);
    hold((AMBIENT_DARK_MV + AMBIENT_LIT_MV) / 2, false, 1000);
    EXPECT(a.lit, 0);                      // між порогами після запуску — темно
    hold(AMBIENT_LIT_MV, false, 1000);
    EXPECT(a.lit, 0);
    hold(AMBIENT_LIT_MV + 1, false, 1000);
    EXPECT(a.lit, 1);
    hold((AMBIENT_DARK_MV + AMBIENT_LIT_MV) / 2, false, 1000);
    EXPECT(a.lit, 1);
    hold(AMBIENT_DARK_MV, false, 1000);
    EXPECT(a.lit, 1);
    hold(AMBIENT_DARK_MV - 1, false, 1000);
    EXPECT(a.lit, 0);
}

static void evening_lamp(void)
{
    printf("вечірня лампа (заміряно на платі) — світло, і Сну немає\n");
    start();
    hold(440, false, 20000);
    EXPECT(a.lit, 1);
    EXPECT(a.asleep, 0);
}

static void noise_is_averaged(void)
{
    printf("шум і мерехтіння лампи згладжуються\n");
    start();
    hold(450, false, 1000);
    for (int i = 0; i < 100; i++) {
        hold(i % 2 ? 900 : 0, false, AMBIENT_SAMPLE_MS);
        EXPECT(a.lit, 1);
    }
    EXPECT(a.mv, 450);
}

static void brightness_range(void)
{
    printf("яскравість: краї й середина\n");
    start();
    EXPECT(a.brightness, AMBIENT_MAX_BRIGHTNESS);
    hold(0, false, 3000);
    EXPECT(a.brightness, AMBIENT_MIN_BRIGHTNESS);
    hold(AMBIENT_DIM_MV, false, 3000);
    EXPECT(a.brightness, AMBIENT_MIN_BRIGHTNESS);
    hold((AMBIENT_DIM_MV + AMBIENT_BRIGHT_MV) / 2, false, 3000);
    EXPECT(a.brightness, (AMBIENT_MIN_BRIGHTNESS + AMBIENT_MAX_BRIGHTNESS) / 2);
    hold(AMBIENT_BRIGHT_MV, false, 3000);
    EXPECT(a.brightness, AMBIENT_MAX_BRIGHTNESS);
    hold(3300, false, 3000);
    EXPECT(a.brightness, AMBIENT_MAX_BRIGHTNESS);
}

static void brightness_is_smooth(void)
{
    printf("яскравість змінюється плавно, за ~1 с, і під час розмови теж\n");
    start();
    hold(3000, true, 1000);
    int prev = a.brightness;
    for (int i = 0; i < 100; i++) {
        hold(0, true, AMBIENT_SAMPLE_MS);
        EXPECT(prev - a.brightness >= 0 && prev - a.brightness <= AMBIENT_BRIGHTNESS_STEP, 1);
        prev = a.brightness;
        if (i == 24) {
            EXPECT(a.brightness > AMBIENT_MIN_BRIGHTNESS, 1);   // за пів секунди ще не дійшла
        }
    }
    EXPECT(a.brightness, AMBIENT_MIN_BRIGHTNESS);
}

static void sleeps_after_delay(void)
{
    printf("Сон після 10 с темряви, пробудження зі світлом\n");
    start();
    hold(100, false, AMBIENT_SLEEP_DELAY_MS - AMBIENT_SAMPLE_MS);
    EXPECT(a.asleep, 0);
    hold(100, false, AMBIENT_SAMPLE_MS);
    EXPECT(a.asleep, 1);
    hold(3000, false, 400);
    EXPECT(a.asleep, 0);
    hold(100, false, 9000);
    EXPECT(a.asleep, 0);
    hold(100, false, 2000);
    EXPECT(a.asleep, 1);
}

static void short_shadow(void)
{
    printf("датчик затулили на 3 с — Сну немає, і відлік починається знову\n");
    start();
    hold(3000, false, 1000);
    hold(100, false, 3000);
    EXPECT(a.lit, 0);
    hold(3000, false, 1000);
    hold(100, false, 9000);
    EXPECT(a.asleep, 0);
}

static void busy_keeps_awake(void)
{
    printf("Звернення, Сесія чи Дзвінок — Сну немає, після них — одразу\n");
    start();
    hold(100, true, 60000);
    EXPECT(a.asleep, 0);
    hold(100, false, AMBIENT_SAMPLE_MS);
    EXPECT(a.asleep, 1);
    hold(100, true, AMBIENT_SAMPLE_MS);
    EXPECT(a.asleep, 0);
}

static void clock_wraps(void)
{
    printf("лічильник мілісекунд переповнюється\n");
    now = 0xFFFFFFFFu - 5000;
    ambient_init(&a, now);
    hold(100, false, 9000);
    EXPECT(a.asleep, 0);
    hold(100, false, 1100);
    EXPECT(a.asleep, 1);
}

int main(void)
{
    thresholds();
    evening_lamp();
    noise_is_averaged();
    brightness_range();
    brightness_is_smooth();
    sleeps_after_delay();
    short_shadow();
    busy_keeps_awake();
    clock_wraps();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}
