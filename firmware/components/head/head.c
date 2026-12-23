#include "head.h"

#include <string.h>

static int pose_angle(head_pose_t pose)
{
    switch (pose) {
    case HEAD_UP: return HEAD_UP_ANGLE;
    case HEAD_DOWN: return HEAD_DOWN_ANGLE;
    case HEAD_LEVEL: break;
    }
    return HEAD_LEVEL_ANGLE;
}

// Таблиця зі spec.md: діє перший рядок, що підходить.
static head_pose_t wanted_pose(const head_input_t *in)
{
    if (in->busy || in->speaking) {
        return HEAD_UP;
    }
    if (in->surprised && !(in->quiet && !in->lit)) {   // привід чутно: темної ночі не рухатися
        return HEAD_UP;
    }
    return in->asleep ? HEAD_DOWN : HEAD_LEVEL;
}

static void move(head_t *h, head_pose_t pose, uint32_t now)
{
    h->pose = pose;
    h->from = h->angle;   // ціль могла змінитися посеред руху
    h->started = now;
    h->duration = pose == HEAD_UP ? HEAD_RAISE_MS : HEAD_LOWER_MS;
    h->moving = true;
    h->pulse = true;
    h->ignore_motion = true;
}

void head_init(head_t *h, uint32_t now)
{
    memset(h, 0, sizeof *h);
    h->angle = HEAD_LEVEL_ANGLE;
    h->wanted = HEAD_LEVEL;
    h->wanted_since = now;
    move(h, HEAD_LEVEL, now);
}

// Розгін і гальмування: 3t² − 2t³, де t — частка часу руху.
static int eased(int from, int to, uint32_t elapsed, uint32_t duration)
{
    int64_t t = elapsed, d = duration;
    return from + (int)((to - from) * t * t * (3 * d - 2 * t) / (d * d * d));
}

void head_tick(head_t *h, const head_input_t *in, uint32_t now)
{
    head_pose_t wanted = wanted_pose(in);
    if (wanted != h->wanted) {
        h->wanted = wanted;
        h->wanted_since = now;
    }
    if (wanted != h->pose && (wanted == HEAD_UP || now - h->wanted_since >= HEAD_LOWER_DELAY_MS)) {
        move(h, wanted, now);
    }

    if (h->moving) {
        uint32_t elapsed = now - h->started;
        if (elapsed < h->duration) {
            h->angle = eased(h->from, pose_angle(h->pose), elapsed, h->duration);
            return;
        }
        h->angle = pose_angle(h->pose);
        h->moving = false;
        h->stopped = now;
    }
    // Прапорці лише гаснуть: переповнення лічильника за тижні спокою їх не вмикає.
    if (now - h->stopped >= HEAD_PULSE_TAIL_MS) {
        h->pulse = false;
    }
    if (now - h->stopped >= HEAD_IGNORE_MOTION_MS) {
        h->ignore_motion = false;
    }
}
