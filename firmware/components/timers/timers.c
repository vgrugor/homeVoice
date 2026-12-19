// Таймери, Будильники й Дзвінки. Запис, що сплив, переходить з active у чергу Дзвінків; queue[0] —
// той, що дзвонить (або чекає, поки пристрій звільниться). Повтор Дзвінка: сигнал → Оголошення
// (або «Пора, роби!») → пауза; після останнього повтору — без паузи, одразу наступний.
// Таймер і Будильник відрізняються лише межами, кількістю повторів і відновленням.
#include "timers.h"

#include <string.h>

static void act(timers_t *t, timers_action_type_t type, int id, const char *text)
{
    timers_action_t a = {.type = type, .id = id, .text = text};
    t->on_action(t->ctx, &a);
}

static bool due(uint32_t at, uint32_t now)
{
    return (int32_t)(now - at) >= 0;
}

void timers_init(timers_t *t, timers_action_cb_t on_action, void *ctx)
{
    memset(t, 0, sizeof *t);
    t->on_action = on_action;
    t->ctx = ctx;
    t->next_id = 1;
}

static int repeats_of(const timers_timer_t *tm)
{
    return tm->kind == TIMERS_KIND_ALARM ? TIMERS_ALARM_RING_REPEATS : TIMERS_RING_REPEATS;
}

static int count_active(const timers_t *t, timers_kind_t kind)
{
    int n = 0;
    for (int i = 0; i < t->active_count; i++) {
        n += t->active[i].kind == kind;
    }
    return n;
}

static bool id_taken(const timers_t *t, int id)
{
    for (int i = 0; i < t->active_count; i++) {
        if (t->active[i].id == id) {
            return true;
        }
    }
    for (int i = 0; i < t->queue_count; i++) {
        if (t->queue[i].id == id) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- Дзвінок

static void play_announcement(timers_t *t)
{
    const timers_timer_t *cur = &t->queue[0];
    t->step = TIMERS_RING_ANNOUNCEMENT;
    if (cur->ann == TIMERS_ANN_READY) {
        act(t, TIMERS_ACT_PLAY_ANNOUNCEMENT, cur->id, NULL);
    } else {
        act(t, TIMERS_ACT_PLAY_FALLBACK, cur->id, NULL);
    }
}

static void play_signal(timers_t *t)
{
    t->step = TIMERS_RING_SIGNAL;
    act(t, TIMERS_ACT_PLAY_SIGNAL, t->queue[0].id, NULL);
}

// Почати Дзвінок першого в черзі, якщо нічого не дзвонить і пристрій вільний.
static void maybe_start_ring(timers_t *t)
{
    if (t->step != TIMERS_RING_NONE || t->busy || t->queue_count == 0) {
        return;
    }
    t->repeat = 1;
    act(t, TIMERS_ACT_SHOW_RING, t->queue[0].id, t->queue[0].label);
    play_signal(t);
}

static void remove_queued(timers_t *t, int index)
{
    act(t, TIMERS_ACT_DISCARD, t->queue[index].id, NULL);
    memmove(&t->queue[index], &t->queue[index + 1], (size_t)(t->queue_count - index - 1) * sizeof t->queue[0]);
    t->queue_count--;
}

// Поточний Дзвінок закінчився (відзвучав або його зупинили).
static void end_ring(timers_t *t)
{
    t->step = TIMERS_RING_NONE;
    remove_queued(t, 0);
    maybe_start_ring(t);
}

// ---------------------------------------------------------------- команди

void timers_copy_text(char *dst, const char *src, size_t size)
{
    if (size == 0) {
        return;
    }
    size_t n = src ? strnlen(src, size - 1) : 0;
    memcpy(dst, src ? src : "", n);
    // Остання літера: назад від кінця до її першого байта (не 10xxxxxx), щонайбільше на 3.
    size_t lead = n;
    while (lead > 0 && n - lead < 4 && ((unsigned char)dst[lead - 1] & 0xC0) == 0x80) {
        lead--;
    }
    if (lead > 0) {
        unsigned char b = (unsigned char)dst[lead - 1];
        size_t need = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1;
        if (n - (lead - 1) < need) {
            n = lead - 1;   // байтів літери менше, ніж обіцяє її перший байт
        }
    }
    dst[n] = 0;
}

// Заповнити запис і попросити озвучити Оголошення. Місце й id перевіряє той, хто викликає.
static void fill(timers_t *t, timers_timer_t *tm, int id, timers_kind_t kind, uint32_t at,
                 const char *label, const char *announcement)
{
    memset(tm, 0, sizeof *tm);
    tm->id = id;
    tm->kind = kind;
    timers_copy_text(tm->label, label, sizeof tm->label);
    tm->due = at;
    bool has_text = announcement && announcement[0];
    tm->ann = has_text ? TIMERS_ANN_PENDING : TIMERS_ANN_FAILED;
    if (has_text) {
        act(t, TIMERS_ACT_SYNTHESIZE, id, announcement);
    }
}

static timers_result_t add(timers_t *t, timers_kind_t kind, uint32_t at, const char *label,
                           const char *announcement, int *id_out)
{
    int max = kind == TIMERS_KIND_ALARM ? TIMERS_MAX_ALARMS : TIMERS_MAX;
    if (count_active(t, kind) >= max) {
        return TIMERS_ERR_FULL;
    }
    int id = t->next_id++;
    if (id_out) {
        *id_out = id;
    }
    fill(t, &t->active[t->active_count++], id, kind, at, label, announcement);
    return TIMERS_OK;
}

timers_result_t timers_set(timers_t *t, uint32_t now, int seconds, const char *label,
                           const char *announcement, int *id_out)
{
    if (seconds < 1 || seconds > TIMERS_MAX_SECONDS) {
        return TIMERS_ERR_RANGE;
    }
    return add(t, TIMERS_KIND_TIMER, now + (uint32_t)seconds * 1000u, label, announcement, id_out);
}

static bool alarm_in_range(uint32_t now, uint32_t at)
{
    int32_t in = (int32_t)(at - now);
    return in > 0 && (uint32_t)in <= TIMERS_ALARM_MAX_MS;
}

timers_result_t timers_set_alarm(timers_t *t, uint32_t now, uint32_t at, const char *label,
                                 const char *announcement, int *id_out)
{
    if (!alarm_in_range(now, at)) {
        return TIMERS_ERR_RANGE;
    }
    return add(t, TIMERS_KIND_ALARM, at, label, announcement, id_out);
}

static void bump_next_id(timers_t *t, int id)
{
    if (id >= t->next_id) {
        t->next_id = id + 1;
    }
}

void timers_reserve_ids(timers_t *t, int max_used)
{
    bump_next_id(t, max_used);
}

timers_result_t timers_restore_alarm(timers_t *t, uint32_t now, int id, uint32_t at,
                                     const char *label, const char *announcement)
{
    if (id <= 0 || id_taken(t, id)) {
        return TIMERS_ERR_ID;
    }
    if (alarm_in_range(now, at)) {
        if (count_active(t, TIMERS_KIND_ALARM) >= TIMERS_MAX_ALARMS) {
            return TIMERS_ERR_FULL;
        }
        bump_next_id(t, id);
        fill(t, &t->active[t->active_count++], id, TIMERS_KIND_ALARM, at, label, announcement);
        return TIMERS_OK;
    }
    int32_t late = (int32_t)(now - at);
    if (late < 0) {
        return TIMERS_ERR_RANGE;   // далі ніж за 24 год
    }
    if ((uint32_t)late > TIMERS_ALARM_LATE_MS) {
        bump_next_id(t, id);   // запис ще може бути в NVS — його id не роздавати
        return TIMERS_ERR_EXPIRED;
    }
    if (t->queue_count >= TIMERS_CAPACITY) {
        return TIMERS_ERR_FULL;
    }
    bump_next_id(t, id);
    fill(t, &t->queue[t->queue_count++], id, TIMERS_KIND_ALARM, at, label, announcement);
    maybe_start_ring(t);
    return TIMERS_OK;
}

int timers_list(const timers_t *t, uint32_t now, timers_info_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < t->active_count; i++) {
        const timers_timer_t *tm = &t->active[i];
        int32_t left = (int32_t)(tm->due - now);
        timers_info_t info = {tm->id, tm->kind, tm->label, tm->due,
                              left > 0 ? (int)((left + 999) / 1000) : 0};
        // вставка за моментом спрацювання; що не вміщається в max — найдальші, відкидаються
        int j = n < max ? n++ : max;
        while (j > 0 && (int32_t)(out[j - 1].due - info.due) > 0) {
            if (j < max) {
                out[j] = out[j - 1];
            }
            j--;
        }
        if (j < max) {
            out[j] = info;
        }
    }
    return n;
}

bool timers_cancel(timers_t *t, int id)
{
    for (int i = 0; i < t->active_count; i++) {
        if (t->active[i].id == id) {
            act(t, TIMERS_ACT_DISCARD, id, NULL);
            memmove(&t->active[i], &t->active[i + 1], (size_t)(t->active_count - i - 1) * sizeof t->active[0]);
            t->active_count--;
            return true;
        }
    }
    for (int i = 0; i < t->queue_count; i++) {
        if (t->queue[i].id == id) {
            if (i == 0 && t->step != TIMERS_RING_NONE) {
                end_ring(t);
            } else {
                remove_queued(t, i);
            }
            return true;
        }
    }
    return false;
}

bool timers_announcement_done(timers_t *t, int id, bool ok)
{
    timers_ann_t ann = ok ? TIMERS_ANN_READY : TIMERS_ANN_FAILED;
    for (int i = 0; i < t->active_count; i++) {
        if (t->active[i].id == id) {
            t->active[i].ann = ann;
            return true;
        }
    }
    for (int i = 0; i < t->queue_count; i++) {
        if (t->queue[i].id == id) {
            t->queue[i].ann = ann;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- події

void timers_handle(timers_t *t, timers_event_t e, uint32_t now)
{
    switch (e) {
    case TIMERS_EV_PLAYBACK_DONE:
        if (t->step == TIMERS_RING_SIGNAL) {
            play_announcement(t);
        } else if (t->step == TIMERS_RING_ANNOUNCEMENT) {
            if (t->repeat >= repeats_of(&t->queue[0])) {
                end_ring(t);
            } else {
                t->step = TIMERS_RING_PAUSE;
                t->pause_until = now + TIMERS_RING_PAUSE_MS;
            }
        }
        break;

    case TIMERS_EV_UTTERANCE:
        t->busy = true;
        if (t->step != TIMERS_RING_NONE) {
            end_ring(t);   // наступний у черзі не почнеться: busy
        }
        break;

    case TIMERS_EV_BUSY:
        t->busy = true;
        break;

    case TIMERS_EV_IDLE:
        t->busy = false;
        maybe_start_ring(t);
        break;
    }
}

void timers_tick(timers_t *t, uint32_t now)
{
    // Ті, що сплили, — у чергу Дзвінків у порядку спрацювання. Черга повна (пристрій довго
    // зайнятий) — решта чекає в active і далі займає своє місце.
    while (t->queue_count < TIMERS_CAPACITY) {
        int first = -1;
        for (int i = 0; i < t->active_count; i++) {
            if (due(t->active[i].due, now) && (first < 0 || (int32_t)(t->active[i].due - t->active[first].due) < 0)) {
                first = i;
            }
        }
        if (first < 0) {
            break;
        }
        t->queue[t->queue_count++] = t->active[first];
        memmove(&t->active[first], &t->active[first + 1], (size_t)(t->active_count - first - 1) * sizeof t->active[0]);
        t->active_count--;
    }

    if (t->step == TIMERS_RING_PAUSE && due(t->pause_until, now)) {
        t->repeat++;
        play_signal(t);
    }
    maybe_start_ring(t);
}
