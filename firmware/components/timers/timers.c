// Таймери й Дзвінки. Таймер, що сплив, переходить з active у чергу Дзвінків; queue[0] — той,
// що дзвонить (або чекає, поки пристрій звільниться). Повтор Дзвінка: сигнал → Оголошення
// (або «Пора, роби!») → пауза; після останнього повтору — без паузи, одразу наступний.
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

timers_result_t timers_set(timers_t *t, uint32_t now, int seconds, const char *label,
                           const char *announcement, int *id_out)
{
    if (seconds < 1 || seconds > TIMERS_MAX_SECONDS) {
        return TIMERS_ERR_RANGE;
    }
    if (t->active_count >= TIMERS_MAX) {
        return TIMERS_ERR_FULL;
    }
    timers_timer_t *tm = &t->active[t->active_count++];
    memset(tm, 0, sizeof *tm);
    tm->id = t->next_id++;
    strncpy(tm->label, label ? label : "", sizeof tm->label - 1);
    tm->due = now + (uint32_t)seconds * 1000u;
    bool has_text = announcement && announcement[0];
    tm->ann = has_text ? TIMERS_ANN_PENDING : TIMERS_ANN_FAILED;
    if (id_out) {
        *id_out = tm->id;
    }
    if (has_text) {
        act(t, TIMERS_ACT_SYNTHESIZE, tm->id, announcement);
    }
    return TIMERS_OK;
}

int timers_list(const timers_t *t, uint32_t now, timers_info_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < t->active_count && n < max; i++) {
        const timers_timer_t *tm = &t->active[i];
        int32_t left = (int32_t)(tm->due - now);
        timers_info_t info = {tm->id, tm->label, left > 0 ? (int)((left + 999) / 1000) : 0};
        // вставка за зростанням часу, що лишився
        int j = n++;
        while (j > 0 && out[j - 1].remaining_seconds > info.remaining_seconds) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = info;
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
            if (t->repeat >= TIMERS_RING_REPEATS) {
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
    // Таймери, що сплили, — у чергу Дзвінків у порядку спрацювання.
    for (;;) {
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
