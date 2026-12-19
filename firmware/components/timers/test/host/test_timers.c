// Сценарії таймерів і Дзвінків. Кожна дія записується коротким словом, тож очікування
// читаються як послідовність: "ring:Чай signal".
#include <stdio.h>
#include <string.h>

#include "timers.h"

static int failures;
static int checks;
static char log_buf[2048];

static void on_action(void *ctx, const timers_action_t *a)
{
    (void)ctx;
    char w[96];
    switch (a->type) {
    case TIMERS_ACT_SYNTHESIZE: snprintf(w, sizeof w, "synth:%d:%s", a->id, a->text); break;
    case TIMERS_ACT_DISCARD: snprintf(w, sizeof w, "discard:%d", a->id); break;
    case TIMERS_ACT_SHOW_RING: snprintf(w, sizeof w, "ring:%s", a->text); break;
    case TIMERS_ACT_PLAY_SIGNAL: snprintf(w, sizeof w, "signal"); break;
    case TIMERS_ACT_PLAY_ANNOUNCEMENT: snprintf(w, sizeof w, "announce:%d", a->id); break;
    case TIMERS_ACT_PLAY_FALLBACK: snprintf(w, sizeof w, "fallback"); break;
    }
    if (log_buf[0]) {
        strncat(log_buf, " ", sizeof log_buf - strlen(log_buf) - 1);
    }
    strncat(log_buf, w, sizeof log_buf - strlen(log_buf) - 1);
}

static timers_t t;
static uint32_t now;

static void start(void)
{
    timers_init(&t, on_action, NULL);
    now = 1000;
    log_buf[0] = 0;
}

static void ev(timers_event_t e) { timers_handle(&t, e, now); }
static void wait_ms(uint32_t ms) { now += ms; timers_tick(&t, now); }
static void wait_s(uint32_t s) { wait_ms(s * 1000); }

static int set(int seconds, const char *label, const char *ann)
{
    int id = -1;
    timers_result_t r = timers_set(&t, now, seconds, label, ann, &id);
    return r == TIMERS_OK ? id : -(int)r;
}

#define EXPECT(want)                                                              \
    do {                                                                          \
        checks++;                                                                 \
        if (strcmp(log_buf, want) != 0) {                                         \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d\n    чекали: «%s»\n    маємо:  «%s»\n",      \
                   __FILE__, __LINE__, want, log_buf);                            \
        }                                                                         \
        log_buf[0] = 0;                                                           \
    } while (0)

#define EXPECT_INT(got, want)                                                     \
    do {                                                                          \
        checks++;                                                                 \
        int got_ = (int)(got); /* раз: got може мати побічні дії */               \
        if (got_ != (int)(want)) {                                                \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d: %s = %d, а чекали %d\n", __FILE__, __LINE__, \
                   #got, got_, (int)(want));                                      \
        }                                                                         \
    } while (0)

// Один повтор Дзвінка: сигнал, Оголошення (want — "announce:N" або "fallback"), пауза.
static void one_repeat(const char *want)
{
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT(want);
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("");                           // пауза
}

// ---------------------------------------------------------------- сценарії

static void set_list_cancel(void)
{
    printf("поставити, перелічити, скасувати\n");
    start();
    int a = set(600, "Чай", "Чай готовий!");
    EXPECT("synth:1:Чай готовий!");
    int b = set(60, "Пельмені", "Пельмені!");
    EXPECT("synth:2:Пельмені!");
    EXPECT_INT(a, 1);
    EXPECT_INT(b, 2);
    wait_s(10);
    timers_info_t info[TIMERS_MAX];
    int n = timers_list(&t, now, info, TIMERS_MAX);
    EXPECT_INT(n, 2);
    EXPECT_INT(info[0].id, 2);            // спершу найближчий
    EXPECT_INT(info[0].remaining_seconds, 50);
    EXPECT_INT(info[1].remaining_seconds, 590);
    EXPECT_INT(strcmp(info[1].label, "Чай"), 0);
    EXPECT_INT(timers_cancel(&t, 1), 1);
    EXPECT("discard:1");
    EXPECT_INT(timers_cancel(&t, 1), 0);  // вдруге — немає
    EXPECT_INT(timers_list(&t, now, info, TIMERS_MAX), 1);
    // id не повторюються
    EXPECT_INT(set(5, "x", ""), 3);
    EXPECT("");                           // без Оголошення нічого озвучувати
}

static void limits(void)
{
    printf("межі: п'ять Таймерів, від 1 с до 24 год\n");
    start();
    EXPECT_INT(set(0, "a", ""), -TIMERS_ERR_RANGE);
    EXPECT_INT(set(TIMERS_MAX_SECONDS + 1, "a", ""), -TIMERS_ERR_RANGE);
    EXPECT_INT(set(TIMERS_MAX_SECONDS, "a", ""), 1);
    for (int i = 0; i < TIMERS_MAX - 1; i++) {
        set(100, "b", "");
    }
    EXPECT_INT(set(100, "c", ""), -TIMERS_ERR_FULL);
    // Таймер, що сплив, уже не займає місця.
    wait_s(100);
    EXPECT_INT(set(100, "c", "") > 0, 1);
    log_buf[0] = 0;
}

static void ring_full_cycle(void)
{
    printf("Дзвінок: три повтори і тиша\n");
    start();
    set(60, "Чай", "Чай!");
    timers_announcement_done(&t, 1, true);
    log_buf[0] = 0;
    wait_s(59);
    EXPECT("");
    wait_s(1);
    EXPECT("ring:Чай signal");
    one_repeat("announce:1");
    wait_ms(TIMERS_RING_PAUSE_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("signal");
    one_repeat("announce:1");
    wait_ms(TIMERS_RING_PAUSE_MS);
    EXPECT("signal");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("announce:1");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:1");                  // після третього — кінець, без паузи
    wait_ms(TIMERS_RING_PAUSE_MS * 3);
    EXPECT("");
    timers_info_t info[TIMERS_MAX];
    EXPECT_INT(timers_list(&t, now, info, TIMERS_MAX), 0);
}

static void fallback_when_not_ready(void)
{
    printf("Оголошення не встигло озвучитись → «Пора, роби!»\n");
    start();
    set(5, "Яйця", "Яйця!");
    log_buf[0] = 0;
    wait_s(5);
    EXPECT("ring:Яйця signal");
    one_repeat("fallback");
    // Озвучилось уже під час Дзвінка — наступний повтор з Оголошенням.
    EXPECT_INT(timers_announcement_done(&t, 1, true), 1);
    wait_ms(TIMERS_RING_PAUSE_MS);
    EXPECT("signal");
    one_repeat("announce:1");
}

static void fallback_when_failed_or_empty(void)
{
    printf("озвучити не вдалося або Оголошення порожнє → «Пора, роби!»\n");
    start();
    set(5, "a", "Текст");
    timers_announcement_done(&t, 1, false);
    set(6, "b", "");
    log_buf[0] = 0;
    wait_s(5);
    EXPECT("ring:a signal");
    one_repeat("fallback");
}

static void utterance_stops_ring(void)
{
    printf("Звернення в паузі зупиняє Дзвінок цілком\n");
    start();
    set(10, "Чай", "Чай!");
    timers_announcement_done(&t, 1, true);
    log_buf[0] = 0;
    wait_s(10);
    EXPECT("ring:Чай signal");
    one_repeat("announce:1");
    ev(TIMERS_EV_UTTERANCE);
    ev(TIMERS_EV_BUSY);
    EXPECT("discard:1");
    ev(TIMERS_EV_IDLE);
    wait_ms(TIMERS_RING_PAUSE_MS * 3);
    EXPECT("");
}

static void utterance_without_ring(void)
{
    printf("Звернення без Дзвінка нічого не чіпає\n");
    start();
    set(100, "a", "");
    log_buf[0] = 0;
    ev(TIMERS_EV_UTTERANCE);
    EXPECT("");
    timers_info_t info[TIMERS_MAX];
    EXPECT_INT(timers_list(&t, now, info, TIMERS_MAX), 1);
}

static void expiry_while_busy(void)
{
    printf("Таймер сплив посеред Звернення → дзвонить після нього\n");
    start();
    set(10, "Чай", "");
    log_buf[0] = 0;
    ev(TIMERS_EV_UTTERANCE);
    ev(TIMERS_EV_BUSY);
    wait_s(10);
    EXPECT("");
    wait_s(5);
    EXPECT("");
    ev(TIMERS_EV_IDLE);
    EXPECT("ring:Чай signal");
}

static void two_timers_queue(void)
{
    printf("два Дзвінки — по черзі\n");
    start();
    set(30, "Перший", "");
    set(40, "Другий", "");
    log_buf[0] = 0;
    wait_s(30);
    EXPECT("ring:Перший signal");
    one_repeat("fallback");
    wait_s(10);                           // другий сплив у паузі першого — чекає
    EXPECT("");
    wait_ms(TIMERS_RING_PAUSE_MS - 10000);
    EXPECT("signal");
    one_repeat("fallback");
    wait_ms(TIMERS_RING_PAUSE_MS);
    EXPECT("signal");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("fallback");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:1 ring:Другий signal");
}

static void utterance_stops_one_then_next_rings(void)
{
    printf("Звернення зупиняє поточний Дзвінок, наступний — після Звернення\n");
    start();
    set(30, "Перший", "");
    set(31, "Другий", "");
    log_buf[0] = 0;
    wait_s(31);
    EXPECT("ring:Перший signal");
    ev(TIMERS_EV_UTTERANCE);
    ev(TIMERS_EV_BUSY);
    EXPECT("discard:1");
    ev(TIMERS_EV_PLAYBACK_DONE);          // сигнал, який перервали, — не наш вже
    EXPECT("");
    ev(TIMERS_EV_IDLE);
    EXPECT("ring:Другий signal");
}

static void cancel_ringing_and_queued(void)
{
    printf("скасувати Таймер, що дзвонить або чекає\n");
    start();
    set(10, "A", "");
    set(11, "B", "");
    set(12, "C", "");
    log_buf[0] = 0;
    wait_s(12);
    EXPECT("ring:A signal");
    EXPECT_INT(timers_cancel(&t, 2), 1);  // B чекає в черзі
    EXPECT("discard:2");
    EXPECT_INT(timers_cancel(&t, 1), 1);  // A дзвонить — одразу наступний
    EXPECT("discard:1 ring:C signal");
}

static void late_announcement_for_cancelled(void)
{
    printf("Оголошення озвучилось для вже скасованого Таймера\n");
    start();
    set(100, "a", "Текст");
    timers_cancel(&t, 1);
    log_buf[0] = 0;
    EXPECT_INT(timers_announcement_done(&t, 1, true), 0);
    EXPECT("");
}

static void ring_finishes_and_announcement_discarded_once(void)
{
    printf("звук Оголошення звільняється рівно раз\n");
    start();
    set(5, "a", "Текст");
    timers_announcement_done(&t, 1, true);
    log_buf[0] = 0;
    wait_s(5);
    EXPECT("ring:a signal");
    ev(TIMERS_EV_UTTERANCE);
    EXPECT("discard:1");
    EXPECT_INT(timers_cancel(&t, 1), 0);
    EXPECT("");
}

// ---------------------------------------------------------------- Будильники

#define MIN_MS (60u * 1000u)
#define HOUR_MS (60u * MIN_MS)

static int set_alarm(uint32_t in_ms, const char *label, const char *ann)
{
    int id = -1;
    timers_result_t r = timers_set_alarm(&t, now, now + in_ms, label, ann, &id);
    return r == TIMERS_OK ? id : -(int)r;
}

// Відновити Будильник із NVS; in_ms < 0 — його час минув стільки тому.
static timers_result_t restore(int id, int32_t in_ms, const char *label, const char *ann)
{
    return timers_restore_alarm(&t, now, id, now + (uint32_t)in_ms, label, ann);
}

// Повтор Дзвінка без Оголошення, що закінчується паузою.
static void fallback_repeat_then_pause(void)
{
    one_repeat("fallback");
    wait_ms(TIMERS_RING_PAUSE_MS);
    EXPECT("signal");
}

static void alarm_set_list_shared_ids(void)
{
    printf("Будильник: поставити, перелічити разом із Таймерами, спільні id\n");
    start();
    EXPECT_INT(set(600, "чай", ""), 1);
    EXPECT_INT(set_alarm(8 * HOUR_MS, "підйом", "Вставай!"), 2);
    EXPECT("synth:2:Вставай!");
    EXPECT_INT(set(60, "яйця", ""), 3);
    EXPECT_INT(set_alarm(30 * MIN_MS, "дзвінок", ""), 4);
    EXPECT("");
    timers_info_t info[TIMERS_CAPACITY];
    int n = timers_list(&t, now, info, TIMERS_CAPACITY);
    EXPECT_INT(n, 4);
    // за моментом спрацювання, обидва види разом
    EXPECT_INT(info[0].id, 3);
    EXPECT_INT(info[0].kind, TIMERS_KIND_TIMER);
    EXPECT_INT(info[1].id, 1);
    EXPECT_INT(info[2].id, 4);
    EXPECT_INT(info[2].kind, TIMERS_KIND_ALARM);
    EXPECT_INT(info[2].due == now + 30 * MIN_MS, 1);
    EXPECT_INT(info[3].id, 2);
    EXPECT_INT(info[3].kind, TIMERS_KIND_ALARM);
    EXPECT_INT(strcmp(info[3].label, "підйом"), 0);
    // список коротший за кількість — найближчі
    n = timers_list(&t, now, info, 2);
    EXPECT_INT(n, 2);
    EXPECT_INT(info[0].id, 3);
    EXPECT_INT(info[1].id, 1);
    // скасування Будильника — тим самим cancel
    EXPECT_INT(timers_cancel(&t, 2), 1);
    EXPECT("discard:2");
    EXPECT_INT(timers_list(&t, now, info, TIMERS_CAPACITY), 3);
}

static void alarm_limits(void)
{
    printf("межі Будильників: п'ять, окремо від Таймерів; від «зараз» до 24 год\n");
    start();
    EXPECT_INT(set_alarm(0, "a", ""), -TIMERS_ERR_RANGE);
    EXPECT_INT(timers_set_alarm(&t, now, now - 1, "a", "", NULL), TIMERS_ERR_RANGE);
    EXPECT_INT(set_alarm(24 * HOUR_MS + 1, "a", ""), -TIMERS_ERR_RANGE);
    EXPECT_INT(set_alarm(24 * HOUR_MS, "a", "") > 0, 1);
    for (int i = 0; i < TIMERS_MAX_ALARMS - 1; i++) {
        EXPECT_INT(set_alarm(HOUR_MS, "b", "") > 0, 1);
    }
    EXPECT_INT(set_alarm(HOUR_MS, "c", ""), -TIMERS_ERR_FULL);
    // Таймери — окремо: усі п'ять ставляться
    for (int i = 0; i < TIMERS_MAX; i++) {
        EXPECT_INT(set(100, "t", "") > 0, 1);
    }
    EXPECT_INT(set(100, "t", ""), -TIMERS_ERR_FULL);
    // і Таймери не забирають місця Будильникам
    EXPECT_INT(timers_cancel(&t, 1), 1);
    EXPECT_INT(set_alarm(HOUR_MS, "c", "") > 0, 1);
    log_buf[0] = 0;
}

static void alarm_rings_five_times(void)
{
    printf("Дзвінок Будильника: п'ять повторів і тиша\n");
    start();
    set_alarm(MIN_MS, "підйом", "Вставай!");
    timers_announcement_done(&t, 1, true);
    log_buf[0] = 0;
    wait_ms(MIN_MS);
    EXPECT("ring:підйом signal");
    for (int i = 0; i < TIMERS_ALARM_RING_REPEATS - 1; i++) {
        one_repeat("announce:1");
        wait_ms(TIMERS_RING_PAUSE_MS);
        EXPECT("signal");
    }
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("announce:1");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:1");                  // після п'ятого — кінець
    wait_ms(TIMERS_RING_PAUSE_MS * 3);
    EXPECT("");
}

static void alarm_then_timer_keep_own_repeats(void)
{
    printf("Будильник і Таймер у черзі: кожен зі своєю кількістю повторів\n");
    start();
    set_alarm(10000, "підйом", "");
    set(11, "чай", "");
    log_buf[0] = 0;
    wait_s(11);
    EXPECT("ring:підйом signal");
    for (int i = 0; i < TIMERS_ALARM_RING_REPEATS - 1; i++) {
        fallback_repeat_then_pause();
    }
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("fallback");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:1 ring:чай signal");
    for (int i = 0; i < TIMERS_RING_REPEATS - 1; i++) {
        fallback_repeat_then_pause();
    }
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("fallback");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:2");                  // у Таймера — три
}

static void cancel_ringing_alarm(void)
{
    printf("скасувати Будильник, що дзвонить; Звернення зупиняє Будильник цілком\n");
    start();
    set_alarm(10000, "a", "");
    set_alarm(20000, "b", "");
    log_buf[0] = 0;
    wait_s(10);
    EXPECT("ring:a signal");
    EXPECT_INT(timers_cancel(&t, 1), 1);
    EXPECT("discard:1");
    wait_s(10);
    EXPECT("ring:b signal");
    fallback_repeat_then_pause();
    fallback_repeat_then_pause();
    ev(TIMERS_EV_UTTERANCE);              // посеред третього повтору
    EXPECT("discard:2");
    ev(TIMERS_EV_IDLE);
    wait_ms(TIMERS_RING_PAUSE_MS * 5);
    EXPECT("");
}

static void restore_future(void)
{
    printf("відновлення: Будильник у майбутньому, з id із NVS\n");
    start();
    EXPECT_INT(restore(7, (int32_t)(8 * HOUR_MS), "підйом", "Вставай!"), TIMERS_OK);
    EXPECT("synth:7:Вставай!");           // Оголошення озвучується знову
    EXPECT_INT(restore(3, (int32_t)HOUR_MS, "інший", ""), TIMERS_OK);
    EXPECT_INT(restore(7, (int32_t)HOUR_MS, "дубль", ""), TIMERS_ERR_ID);
    EXPECT_INT(restore(0, (int32_t)HOUR_MS, "нуль", ""), TIMERS_ERR_ID);
    EXPECT_INT(restore(9, (int32_t)(24 * HOUR_MS + 1), "далеко", ""), TIMERS_ERR_RANGE);
    // нові id — після найбільшого відновленого
    EXPECT_INT(set(60, "чай", ""), 8);
    EXPECT_INT(set_alarm(HOUR_MS, "x", ""), 9);
    timers_info_t info[TIMERS_CAPACITY];
    EXPECT_INT(timers_list(&t, now, info, TIMERS_CAPACITY), 4);
    EXPECT_INT(info[3].id, 7);
    EXPECT_INT(info[3].kind, TIMERS_KIND_ALARM);
    timers_cancel(&t, 8);
    timers_cancel(&t, 9);
    log_buf[0] = 0;
    wait_ms(HOUR_MS);
    EXPECT("ring:інший signal");          // відновлений дзвонить, як звичайний
}

static void restore_just_missed(void)
{
    printf("відновлення: пропущений ≤ 30 хв тому — дзвонить одразу\n");
    start();
    EXPECT_INT(restore(4, -(int32_t)(10 * MIN_MS), "підйом", "Вставай!"), TIMERS_OK);
    EXPECT("synth:4:Вставай! ring:підйом signal");
    EXPECT_INT(restore(5, -(int32_t)TIMERS_ALARM_LATE_MS, "межа", ""), TIMERS_OK);
    EXPECT("");                           // у черзі за першим
    timers_info_t info[TIMERS_CAPACITY];
    EXPECT_INT(timers_list(&t, now, info, TIMERS_CAPACITY), 0);  // уже не «поставлені»
    EXPECT_INT(set(60, "чай", ""), 6);
    log_buf[0] = 0;
    for (int i = 0; i < TIMERS_ALARM_RING_REPEATS - 1; i++) {
        fallback_repeat_then_pause();
    }
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("fallback");
    ev(TIMERS_EV_PLAYBACK_DONE);
    EXPECT("discard:4 ring:межа signal");
}

static void restore_long_missed(void)
{
    printf("відновлення: пропущений давніше 30 хв — відкинути\n");
    start();
    EXPECT_INT(restore(4, -(int32_t)(TIMERS_ALARM_LATE_MS + 1), "підйом", "Вставай!"), TIMERS_ERR_EXPIRED);
    EXPECT("");
    wait_s(1);
    EXPECT("");
    // id усе одно не повториться
    EXPECT_INT(set(60, "чай", ""), 5);
}

static void reserved_ids_not_given_out(void)
{
    printf("id записів, що чекають відновлення, не роздаються новим\n");
    start();
    timers_reserve_ids(&t, 6);
    EXPECT_INT(set(60, "чай", ""), 7);    // Таймер до NTP — не забирає id Будильника
    timers_reserve_ids(&t, 3);            // менший — нічого не змінює
    EXPECT_INT(set_alarm(HOUR_MS, "a", ""), 8);
    EXPECT_INT(restore(6, (int32_t)HOUR_MS, "підйом", ""), TIMERS_OK);
}

static void restore_respects_limit(void)
{
    printf("відновлення: не більше п'яти Будильників\n");
    start();
    for (int i = 1; i <= TIMERS_MAX_ALARMS; i++) {
        EXPECT_INT(restore(i, (int32_t)HOUR_MS, "a", ""), TIMERS_OK);
    }
    EXPECT_INT(restore(10, (int32_t)HOUR_MS, "a", ""), TIMERS_ERR_FULL);
}

static void queue_never_overflows(void)
{
    printf("черга Дзвінків не переповнюється, поки пристрій зайнятий\n");
    start();
    ev(TIMERS_EV_BUSY);
    for (int i = 0; i < TIMERS_MAX; i++) {
        set(1, "t", "");
        set_alarm(1000, "a", "");
    }
    wait_s(1);                            // десятеро в черзі
    for (int i = 0; i < TIMERS_MAX; i++) {
        EXPECT_INT(set(1, "u", "") > 0, 1);
    }
    wait_s(1);                            // місця в черзі нема — лишаються поставленими
    EXPECT_INT(set(1, "u", ""), -TIMERS_ERR_FULL);
    timers_info_t info[TIMERS_CAPACITY];
    EXPECT_INT(timers_list(&t, now, info, TIMERS_CAPACITY), TIMERS_MAX);
    EXPECT_INT(info[0].remaining_seconds, 0);
    log_buf[0] = 0;
    ev(TIMERS_EV_IDLE);
    EXPECT("ring:t signal");
    ev(TIMERS_EV_UTTERANCE);
    EXPECT("discard:1");
    wait_s(1);                            // звільнилось місце — один перейшов у чергу
    EXPECT_INT(timers_list(&t, now, info, TIMERS_CAPACITY), TIMERS_MAX - 1);
}

// ---------------------------------------------------------------- обрізання тексту

#define EXPECT_STR(got, want)                                                     \
    do {                                                                          \
        checks++;                                                                 \
        if (strcmp((got), (want)) != 0) {                                         \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d\n    чекали: «%s»\n    маємо:  «%s»\n",      \
                   __FILE__, __LINE__, (want), (got));                            \
        }                                                                         \
    } while (0)

// Довгий текст обрізається на межі символу UTF-8, а не посеред двобайтової літери.
static void copy_text_keeps_whole_characters(void)
{
    char buf[8];
    timers_copy_text(buf, "абвгд", sizeof buf);      // 10 байтів; влізло б 7 — це 3,5 літери
    EXPECT_STR(buf, "абв");
    timers_copy_text(buf, "чай", sizeof buf);        // 6 байтів — цілком
    EXPECT_STR(buf, "чай");
    timers_copy_text(buf, "abcdefghij", sizeof buf); // ASCII — до краю
    EXPECT_STR(buf, "abcdefg");
    timers_copy_text(buf, "ab€€", sizeof buf);       // € — 3 байти: «ab€» = 5, другий не влазить
    EXPECT_STR(buf, "ab€");
    timers_copy_text(buf, "ab\xd0", sizeof buf);     // уже обрізаний запис із NVS
    EXPECT_STR(buf, "ab");
    timers_copy_text(buf, NULL, sizeof buf);
    EXPECT_STR(buf, "");
}

static void long_label_cut_on_character(void)
{
    start();
    // 36 байтів, а мітка вміщає 31: 31-й байт — перша половина «ь», її відкидаємо.
    int id = set_alarm(HOUR_MS, "будильник на восьму", "");
    timers_info_t info[1];
    timers_list(&t, now, info, 1);
    EXPECT_INT(id, 1);
    EXPECT_STR(info[0].label, "будильник на вос");
}

static void restored_broken_label_repaired(void)
{
    start();
    EXPECT_INT(restore(3, HOUR_MS, "будильник на 8 ве\xd0", ""), TIMERS_OK);
    timers_info_t info[1];
    timers_list(&t, now, info, 1);
    EXPECT_STR(info[0].label, "будильник на 8 ве");
}

int main(void)
{
    set_list_cancel();
    limits();
    ring_full_cycle();
    fallback_when_not_ready();
    fallback_when_failed_or_empty();
    utterance_stops_ring();
    utterance_without_ring();
    expiry_while_busy();
    two_timers_queue();
    utterance_stops_one_then_next_rings();
    cancel_ringing_and_queued();
    late_announcement_for_cancelled();
    ring_finishes_and_announcement_discarded_once();
    alarm_set_list_shared_ids();
    alarm_limits();
    alarm_rings_five_times();
    alarm_then_timer_keep_own_repeats();
    cancel_ringing_alarm();
    restore_future();
    restore_just_missed();
    restore_long_missed();
    restore_respects_limit();
    reserved_ids_not_given_out();
    queue_never_overflows();
    copy_text_keeps_whole_characters();
    long_label_cut_on_character();
    restored_broken_label_repaired();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}
