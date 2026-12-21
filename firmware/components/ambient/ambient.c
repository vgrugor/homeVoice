#include "ambient.h"

#include <string.h>

void ambient_init(ambient_t *a, uint32_t now)
{
    memset(a, 0, sizeof *a);
    a->brightness = AMBIENT_MAX_BRIGHTNESS;
    a->dark_since = now;
}

static int average(ambient_t *a, int mv)
{
    a->samples[a->next] = mv;
    a->next = (a->next + 1) % AMBIENT_SAMPLES;
    if (a->count < AMBIENT_SAMPLES) {
        a->count++;
    }
    int sum = 0;
    for (int i = 0; i < a->count; i++) {
        sum += a->samples[i];
    }
    return sum / a->count;
}

static int target_brightness(int mv)
{
    if (mv <= AMBIENT_DIM_MV) {
        return AMBIENT_MIN_BRIGHTNESS;
    }
    if (mv >= AMBIENT_BRIGHT_MV) {
        return AMBIENT_MAX_BRIGHTNESS;
    }
    return AMBIENT_MIN_BRIGHTNESS + (mv - AMBIENT_DIM_MV) *
           (AMBIENT_MAX_BRIGHTNESS - AMBIENT_MIN_BRIGHTNESS) / (AMBIENT_BRIGHT_MV - AMBIENT_DIM_MV);
}

void ambient_sample(ambient_t *a, int mv, bool busy, uint32_t now)
{
    a->mv = average(a, mv);

    if (a->mv > AMBIENT_LIT_MV) {
        a->lit = true;
    } else if (a->mv < AMBIENT_DARK_MV && a->lit) {
        a->lit = false;
        a->dark_since = now;
    }

    if (a->lit || busy) {
        a->asleep = false;
    } else if (now - a->dark_since >= AMBIENT_SLEEP_DELAY_MS) {
        a->asleep = true;
    }

    int diff = target_brightness(a->mv) - a->brightness;
    if (diff > AMBIENT_BRIGHTNESS_STEP) {
        diff = AMBIENT_BRIGHTNESS_STEP;
    } else if (diff < -AMBIENT_BRIGHTNESS_STEP) {
        diff = -AMBIENT_BRIGHTNESS_STEP;
    }
    a->brightness += diff;
}
