#include "motion.h"

#include <string.h>

static bool before(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) < 0;
}

void motion_init(motion_t *m)
{
    memset(m, 0, sizeof *m);
}

motion_decision_t motion_on_movement(motion_t *m, const motion_conditions_t *c, uint32_t now)
{
    if (m->joking || c->busy) {
        return MOTION_NOTHING;
    }
    if ((c->quiet && !c->lit) || !c->online) {
        return MOTION_SILENT;
    }
    if (m->joked_before && before(now, m->last_joke_end + MOTION_JOKE_INTERVAL_MS)) {
        return MOTION_NOTHING;
    }
    if (m->retry_wait && before(now, m->retry_after)) {
        return MOTION_NOTHING;
    }
    m->joking = true;
    return MOTION_JOKE;
}

void motion_joke_done(motion_t *m, bool ok, uint32_t now)
{
    m->joking = false;
    if (ok) {
        m->joked_before = true;
        m->last_joke_end = now;
        m->retry_wait = false;
    } else {
        m->retry_wait = true;
        m->retry_after = now + MOTION_RETRY_MS;
    }
}

bool motion_is_quiet(int minute, int start, int end)
{
    if (start == end) {
        return false;
    }
    if (start < end) {
        return minute >= start && minute < end;
    }
    return minute >= start || minute < end;   // через північ
}
