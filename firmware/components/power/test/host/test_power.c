// Сценарії Мережі, Відключень і Повідомлень про них.
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "power.h"

static int failures;
static int checks;

#define EXPECT(got, want)                                                                \
    do {                                                                                 \
        checks++;                                                                        \
        long long g_ = (long long)(got), w_ = (long long)(want);                         \
        if (g_ != w_) {                                                                  \
            failures++;                                                                  \
            printf("  НЕ ПРОЙШЛО %s:%d: %s = %lld, а чекали %lld\n", __FILE__, __LINE__, \
                   #got, g_, w_);                                                        \
        }                                                                                \
    } while (0)

#define T0 1800000000LL   // час UNIX на початку кожного сценарію

static power_t p;
static uint32_t now;
static int64_t wall_ms;        // справжній час; пристрій знає його, лише коли clock_known
static bool clock_known, busy, quiet;
static int saves, offs, ons;   // записи в NVS і Повідомлення, що прозвучали
static power_record_t nvs;

static int64_t wall(void) { return clock_known ? wall_ms / 1000 : 0; }

static void boot(uint32_t at, const power_record_t *saved)
{
    now = at;
    power_init(&p, saved);
    saves = offs = ons = 0;
}

static void start_at(uint32_t at)
{
    wall_ms = T0 * 1000;
    clock_known = true;
    busy = quiet = false;
    nvs = (power_record_t){0};
    boot(at, NULL);
}

static void start(void) { start_at(5000); }

// Тримати рівень датчика ms мілісекунд. speak — одразу грати Повідомлення, коли можна.
static void hold_(bool level, uint32_t ms, bool speak)
{
    for (uint32_t t = 0; t < ms; t += POWER_SAMPLE_MS) {
        now += POWER_SAMPLE_MS;
        wall_ms += POWER_SAMPLE_MS;
        power_input_t in = {.level = level, .busy = busy, .quiet = quiet, .wall = wall()};
        if (power_sample(&p, &in, now)) {
            saves++;
            nvs = p.record;
        }
        power_notice_t n = power_notice(&p);
        if (speak && n != POWER_NOTICE_NONE) {
            EXPECT(power_notice_start(&p, p.notice_id), 1);
            offs += n == POWER_NOTICE_OFF;
            ons += n == POWER_NOTICE_ON;
        }
    }
}

static void on(uint32_t ms) { hold_(true, ms, true); }
static void off(uint32_t ms) { hold_(false, ms, true); }

static void steady(void)
{
    printf("Мережа є — нічого\n");
    start();
    on(600000);
    EXPECT(p.mains, 1);
    EXPECT(saves + offs + ons, 0);
    power_info_t i = power_info(&p, wall(), now);
    EXPECT(i.mains, 1);
    EXPECT(i.has_last, 0);
    EXPECT(power_last_seconds(&p), -1);
}

static void short_gap(void)
{
    printf("1 с — навіть значка немає\n");
    start();
    on(10000);
    off(1000);
    EXPECT(p.mains, 1);
    on(60000);
    EXPECT(p.mains, 1);
    EXPECT(saves + offs + ons, 0);
}

static void icon_threshold(void)
{
    printf("значок — рівно від 3 с, зникає через 3 с\n");
    start();
    on(10000);
    off(POWER_LOST_MS);
    EXPECT(p.mains, 1);
    off(100);
    EXPECT(p.mains, 0);
    on(POWER_BACK_MS);
    EXPECT(p.mains, 0);
    on(100);
    EXPECT(p.mains, 1);
}

static void relay_blink(void)
{
    printf("30 с (блимання з Реле напруги) — лише значок, останнє Відключення те саме\n");
    start();
    on(10000);
    off(100000);
    on(60000);
    power_record_t before = p.record;
    saves = offs = ons = 0;
    off(30000);
    EXPECT(p.mains, 0);
    EXPECT(p.outage, 0);
    power_info_t i = power_info(&p, wall(), now);
    EXPECT(i.mains, 0);
    EXPECT(i.seconds, 29);   // перший відлік без напруги — через 0,1 с
    on(60000);
    EXPECT(p.mains, 1);
    EXPECT(saves + offs + ons, 0);
    EXPECT(p.record.from, before.from);
    EXPECT(p.record.to, before.to);
    EXPECT(power_info(&p, wall(), now).has_last, 1);
}

static void outage(void)
{
    printf("45 с — Відключення: запис, обидва Повідомлення, справжні межі\n");
    start();
    on(10000);
    off(POWER_OUTAGE_MS);
    EXPECT(offs, 0);
    off(100);
    EXPECT(offs, 1);
    EXPECT(saves, 1);
    EXPECT(nvs.from, T0 + 10);   // момент зникнення, а не кінець очікування
    EXPECT(nvs.to, 0);
    off(4900);
    EXPECT(offs, 1);
    on(POWER_BACK_MS);
    EXPECT(ons, 0);
    on(100);
    EXPECT(ons, 1);
    EXPECT(saves, 2);
    EXPECT(nvs.from, T0 + 10);
    EXPECT(nvs.to, T0 + 55);
    EXPECT(power_last_seconds(&p), 45);
    on(600000);
    EXPECT(offs, 1);
    EXPECT(ons, 1);
    EXPECT(saves, 2);
}

static void flicker_inside_outage(void)
{
    printf("напруга на 2 с посеред відсутності відліку не скидає\n");
    start();
    on(10000);
    off(20000);
    on(2000);
    EXPECT(p.mains, 0);
    off(18100);
    EXPECT(p.outage, 1);
    EXPECT(offs, 1);
    EXPECT(p.record.from, T0 + 10);
}

static void waits_while_busy(void)
{
    printf("зайнято — чекає на спокій\n");
    start();
    on(10000);
    busy = true;
    off(100000);
    EXPECT(offs, 0);
    EXPECT(saves, 1);                 // записуємо, не чекаючи
    EXPECT(power_notice_waiting(&p), 1);
    busy = false;
    off(100);
    EXPECT(offs, 1);
    EXPECT(power_notice_waiting(&p), 0);
}

static void both_cancelled(void)
{
    printf("повернулася, поки «вимкнули» чекало, — обидва скасовано, запис є\n");
    start();
    on(10000);
    busy = true;
    off(100000);
    on(10000);
    busy = false;
    on(600000);
    EXPECT(offs + ons, 0);
    EXPECT(nvs.to, T0 + 110);
}

static void wait_limit(void)
{
    printf("межа 5 хв: далі мовчить, а про повернення каже\n");
    start();
    on(10000);
    busy = true;
    off(POWER_OUTAGE_MS + POWER_NOTICE_WAIT_MS);
    EXPECT(power_notice_waiting(&p), 1);
    off(100);
    EXPECT(power_notice_waiting(&p), 0);
    busy = false;
    off(600000);
    EXPECT(offs, 0);
    on(10000);
    EXPECT(ons, 1);
}

static void blink_while_on_waits(void)
{
    printf("блимнула, поки чекало «повернулося»: не каже без Мережі, каже потім\n");
    start();
    on(10000);
    off(60000);
    EXPECT(offs, 1);
    busy = true;
    on(10000);
    off(1000);
    busy = false;
    off(1000);
    EXPECT(ons, 0);                   // напруги просто зараз немає
    off(28000);
    EXPECT(ons, 0);
    on(10000);
    EXPECT(ons, 1);
    EXPECT(offs, 1);
}

static void second_outage_while_on_waits(void)
{
    printf("нове Відключення, поки чекало «повернулося», — обидва скасовано\n");
    start();
    on(10000);
    off(60000);
    busy = true;
    on(20000);
    off(60000);
    busy = false;
    off(60000);
    EXPECT(offs, 1);
    EXPECT(ons, 0);
    EXPECT(nvs.from, T0 + 90);        // запис — уже про нове
    EXPECT(nvs.to, 0);
    on(10000);
    EXPECT(ons, 1);
}

static void quiet_hours(void)
{
    printf("Тихі години — без звуку, зі значком і записом; уранці не наздоганяє\n");
    start();
    on(10000);
    quiet = true;
    off(100000);
    EXPECT(p.mains, 0);
    EXPECT(saves, 1);
    quiet = false;
    off(600000);
    EXPECT(offs, 0);
    on(10000);
    EXPECT(ons, 1);                   // повернулася вже не в Тихі години

    start();
    on(10000);
    off(100000);
    quiet = true;
    on(10000);
    quiet = false;
    on(600000);
    EXPECT(offs, 1);
    EXPECT(ons, 0);
}

static void unknown_time(void)
{
    printf("час невідомий: чекає на нього до 5 хв, межі рахує назад\n");
    start();
    clock_known = false;
    on(10000);
    off(100000);
    EXPECT(offs, 0);
    EXPECT(saves, 0);
    power_info_t i = power_info(&p, wall(), now);
    EXPECT(i.since, 0);
    EXPECT(i.seconds, 99);
    clock_known = true;
    off(100);
    EXPECT(offs, 1);
    EXPECT(saves, 1);
    EXPECT(nvs.from, T0 + 10);

    start();
    clock_known = false;
    on(10000);
    off(POWER_OUTAGE_MS + POWER_NOTICE_WAIT_MS + 100);
    clock_known = true;
    off(1000);
    EXPECT(offs, 0);
    EXPECT(nvs.from, T0 + 10);        // запис однаково з'явився

    start();                          // увесь час без годинника
    clock_known = false;
    on(10000);
    off(60000);
    on(10000);
    EXPECT(saves, 0);
    EXPECT(power_info(&p, wall(), now).has_last, 0);
    clock_known = true;
    on(100);
    EXPECT(saves, 1);
    EXPECT(nvs.from, T0 + 10);
    EXPECT(nvs.to, T0 + 70);
    EXPECT(offs + ons, 0);

    start();                          // друге Відключення без годинника витісняє перше
    clock_known = false;
    on(10000);
    off(60000);
    on(10000);
    off(60000);
    clock_known = true;
    off(100);
    EXPECT(saves, 1);
    EXPECT(nvs.from, T0 + 80);
    EXPECT(nvs.to, 0);

    start();                          // без годинника Тихі години нічого не вирішують
    clock_known = false;
    quiet = true;
    on(10000);
    off(60000);
    clock_known = true;
    quiet = false;
    off(100);
    EXPECT(offs, 1);

    start();                          // вночі, годинник прийшов пізніше
    clock_known = false;
    quiet = true;
    on(10000);
    off(60000);
    clock_known = true;
    off(60000);
    EXPECT(offs, 0);
}

static void preparing_sound(void)
{
    printf("поки звук готується: зайнято — чекати, інша зміна — викинути\n");
    start();
    on(10000);
    hold_(false, POWER_OUTAGE_MS + 100, false);
    EXPECT(power_notice(&p), POWER_NOTICE_OFF);
    unsigned id = p.notice_id;
    busy = true;
    hold_(false, 5000, false);
    EXPECT(power_notice(&p), POWER_NOTICE_NONE);
    EXPECT(power_notice_start(&p, id), 0);
    EXPECT(power_notice_waiting(&p), 1);
    busy = false;
    hold_(false, 100, false);
    EXPECT(power_notice_start(&p, id), 1);
    EXPECT(power_notice_start(&p, id), 0);   // двічі не грає

    start();
    on(10000);
    hold_(false, POWER_OUTAGE_MS + 100, false);
    id = p.notice_id;
    hold_(true, 100, false);                 // напруга щойно повернулася
    EXPECT(power_notice_start(&p, id), 0);
    hold_(true, 10000, false);
    EXPECT(power_notice_waiting(&p), 0);
    EXPECT(p.notice_id != id, 1);
    hold_(false, POWER_OUTAGE_MS + 100, false);
    EXPECT(power_notice(&p), POWER_NOTICE_OFF);
    EXPECT(power_notice_start(&p, id), 0);   // звук від попереднього Відключення
}

static void reboots(void)
{
    const power_record_t closed = {.from = T0 - 7200, .to = T0 - 3600};
    const power_record_t open = {.from = T0 - 600};

    printf("запуск: запис закритий, Мережа є — нічого\n");
    start();
    boot(100, &closed);
    on(600000);
    EXPECT(saves + offs + ons, 0);
    EXPECT(power_info(&p, wall(), now).has_last, 1);
    EXPECT(power_last_seconds(&p), 3600);

    printf("запуск: запису немає або закритий, Мережі немає — 40 с від запуску\n");
    for (int i = 0; i < 2; i++) {
        start();
        boot(100, i ? &closed : NULL);
        off(POWER_OUTAGE_MS);
        EXPECT(p.mains, 0);
        EXPECT(offs, 0);
        off(100);
        EXPECT(offs, 1);
        EXPECT(nvs.from, T0);
        EXPECT(nvs.to, 0);
    }

    printf("запуск: запис відкритий, Мережі немає — триває, без повторення\n");
    start();
    boot(100, &open);
    clock_known = false;
    off(1000);
    EXPECT(p.mains, 0);                      // значок одразу
    EXPECT(power_info(&p, wall(), now).seconds, -1);
    EXPECT(power_info(&p, wall(), now).since, T0 - 600);
    clock_known = true;
    off(599000);
    EXPECT(offs + saves, 0);
    EXPECT(power_info(&p, wall(), now).seconds, 1200);
    on(10000);
    EXPECT(ons, 1);
    EXPECT(nvs.from, T0 - 600);
    EXPECT(nvs.to, T0 + 600);

    printf("запуск: запис відкритий, Мережа є — закриває часом запуску й каже\n");
    start();
    boot(100, &open);
    clock_known = false;
    on(20000);
    EXPECT(p.mains, 1);
    EXPECT(ons + saves, 0);
    clock_known = true;
    on(100);
    EXPECT(ons, 1);
    EXPECT(offs, 0);
    EXPECT(saves, 1);
    EXPECT(nvs.to, T0);
    EXPECT(power_last_seconds(&p), 600);

    printf("запуск: зіпсований запис — як без запису\n");
    const power_record_t bad[] = {{.from = -5}, {.from = 0, .to = 7}, {.from = T0, .to = T0 - 1}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        start();
        boot(100, &bad[i]);
        on(60000);
        EXPECT(p.mains, 1);
        EXPECT(saves + offs + ons, 0);
        EXPECT(power_info(&p, wall(), now).has_last, 0);
    }
}

static void clock_moved_back(void)
{
    printf("годинник підвели назад — тривалість не від'ємна\n");
    start();
    on(10000);
    off(60000);
    wall_ms -= 3600 * 1000;
    EXPECT(power_info(&p, wall(), now).seconds, 0);
    on(10000);
    EXPECT(power_last_seconds(&p), 0);
}

static void ms_overflow(void)
{
    printf("лічильник мілісекунд переповнюється будь-де посеред Відключення\n");
    const uint32_t before[] = {5000, 12000, 30000, 49000, 62000, 71000};
    for (size_t i = 0; i < sizeof before / sizeof before[0]; i++) {
        start_at(0u - before[i]);
        on(10000);
        off(POWER_OUTAGE_MS);
        EXPECT(offs, 0);
        off(60000 - POWER_OUTAGE_MS);
        EXPECT(offs, 1);
        on(10000);
        EXPECT(ons, 1);
        EXPECT(nvs.from, T0 + 10);
        EXPECT(nvs.to, T0 + 70);
    }
}

static void duration(void)
{
    printf("тривалість словами\n");
    const struct { int64_t s; const char *want; } cases[] = {
        {0, "1 хв"}, {40, "1 хв"}, {89, "1 хв"}, {90, "2 хв"}, {3569, "59 хв"}, {3570, "1 год"},
        {7200, "2 год"}, {8100, "2 год 15 хв"}, {360000, "100 год"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char text[POWER_DURATION_LEN];
        power_duration_text(cases[i].s, text, sizeof text);
        EXPECT(strcmp(text, cases[i].want), 0);
    }
}

int main(void)
{
    steady();
    short_gap();
    icon_threshold();
    relay_blink();
    outage();
    flicker_inside_outage();
    waits_while_busy();
    both_cancelled();
    wait_limit();
    blink_while_on_waits();
    second_outage_while_on_waits();
    quiet_hours();
    unknown_time();
    preparing_sound();
    reboots();
    clock_moved_back();
    ms_overflow();
    duration();
    printf("%d перевірок, не пройшло %d\n", checks, failures);
    return failures ? 1 : 0;
}
