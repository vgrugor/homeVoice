#include "power.h"

#include <stdio.h>
#include <string.h>

void power_init(power_t *p, const power_record_t *saved)
{
    memset(p, 0, sizeof *p);
    p->mains = true;
    if (!saved || saved->from <= 0 || (saved->to != 0 && saved->to < saved->from)) {
        return;
    }
    p->record = *saved;
    if (saved->to == 0) {
        p->mains = false;
        p->outage = true;
        p->told = true;
    }
}

static int64_t wall_at(int64_t wall, uint32_t now, uint32_t at)
{
    return wall - (now - at) / 1000;
}

static void track_mains(power_t *p, bool level, uint32_t now)
{
    if (!p->started || level != p->level) {
        p->started = true;
        p->level = level;
        p->level_since = now;
    }
    uint32_t held = now - p->level_since;
    if (p->mains && !level && held >= POWER_LOST_MS) {
        p->mains = false;
        p->lost_at = p->level_since;
        p->lost_at_known = true;
    } else if (!p->mains && level && held >= POWER_BACK_MS) {
        p->mains = true;
        if (p->outage) {
            p->outage = false;
            p->to_ms = p->level_since;
            p->to_pending = true;
            p->notice_id++;
        }
    }
    if (!p->mains && !p->outage && now - p->lost_at >= POWER_OUTAGE_MS) {
        p->outage = true;
        p->record = (power_record_t){0};
        p->from_ms = p->lost_at;
        p->from_pending = true;
        p->to_pending = false;
        p->notice_id++;
    }
}

// Межі Відключення — у час UNIX, щойно він відомий.
static bool resolve_record(power_t *p, int64_t wall, uint32_t now)
{
    if (wall == 0 || (!p->from_pending && !p->to_pending)) {
        return false;
    }
    if (p->from_pending) {
        p->record.from = wall_at(wall, now, p->from_ms);
        p->from_pending = false;
    }
    if (p->to_pending) {
        int64_t to = wall_at(wall, now, p->to_ms);
        p->record.to = to > p->record.from ? to : p->record.from;   // годинник могли підвести назад
        p->to_pending = false;
    }
    return true;
}

// Повідомлення потрібне, поки те, що людина знає, не збігається з дійсністю. Тому зміна туди й
// назад, про яку не встигли сказати, скасовує обидва Повідомлення.
static void track_notice(power_t *p, const power_input_t *in, uint32_t now)
{
    p->can_speak = false;
    // mains == outage: Мережа блимнула, поки чекало «повернулося». Казати його зарано.
    if (p->outage == p->told || p->mains == p->outage) {
        p->waiting = false;
        return;
    }
    if (!p->waiting) {
        p->waiting = true;
        p->waiting_since = now;
    }
    bool silent = in->wall != 0 && in->quiet;
    if (silent || now - p->waiting_since >= POWER_NOTICE_WAIT_MS) {
        p->told = p->outage;   // мовчимо й не наздоганяємо
        p->waiting = false;
        return;
    }
    p->can_speak = !in->busy && in->wall != 0 && p->level == p->mains;
}

bool power_sample(power_t *p, const power_input_t *in, uint32_t now)
{
    track_mains(p, in->level, now);
    bool save = resolve_record(p, in->wall, now);
    track_notice(p, in, now);
    return save;
}

power_notice_t power_notice(const power_t *p)
{
    if (!p->can_speak) {
        return POWER_NOTICE_NONE;
    }
    return p->outage ? POWER_NOTICE_OFF : POWER_NOTICE_ON;
}

bool power_notice_start(power_t *p, unsigned id)
{
    if (!p->can_speak || id != p->notice_id) {
        return false;
    }
    p->told = p->outage;
    p->waiting = false;
    p->can_speak = false;
    return true;
}

bool power_notice_waiting(const power_t *p)
{
    return p->waiting;
}

power_info_t power_info(const power_t *p, int64_t wall, uint32_t now)
{
    power_info_t info = {.mains = p->mains, .seconds = -1};
    if (p->mains) {
        info.has_last = p->record.from != 0 && p->record.to != 0;
        return info;
    }
    if (p->outage && p->record.from != 0) {
        info.since = p->record.from;
    } else if (p->lost_at_known && wall != 0) {
        info.since = wall_at(wall, now, p->lost_at);
    }
    if (info.since != 0 && wall != 0) {
        info.seconds = wall > info.since ? wall - info.since : 0;
    } else if (p->lost_at_known) {
        info.seconds = (now - p->lost_at) / 1000;
    }
    return info;
}

int64_t power_last_seconds(const power_t *p)
{
    if (p->record.from == 0 || p->record.to == 0) {
        return -1;
    }
    return p->record.to - p->record.from;
}

void power_duration_text(int64_t seconds, char *out, size_t size)
{
    int64_t minutes = (seconds + 30) / 60;
    if (minutes < 1) {
        minutes = 1;
    }
    long long h = minutes / 60, m = minutes % 60;
    if (h == 0) {
        snprintf(out, size, "%lld хв", m);
    } else if (m == 0) {
        snprintf(out, size, "%lld год", h);
    } else {
        snprintf(out, size, "%lld год %lld хв", h, m);
    }
}
