// Див. lights.h.
#include "lights.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NO_RESPONSE "світильник не відповідає"

static const char *PLACE_NAMES[LIGHTS_PLACE_COUNT] = {
    [LIGHTS_OUTDOOR] = "outdoor",
};

// Зони так, як їх називає API плати; людські назви (гараж, стіл, турнік) — в описі функції.
static const char *ZONES[] = {"all", "front", "middle", "back"};

bool lights_is_function(const char *name)
{
    return name && (strcmp(name, "get_lights") == 0 || strcmp(name, "set_light") == 0 ||
                    strcmp(name, "set_light_timer") == 0);
}

const char *lights_place_name(lights_place_t place)
{
    return place >= 0 && place < LIGHTS_PLACE_COUNT ? PLACE_NAMES[place] : "";
}

static bool place_arg(const cJSON *args, lights_place_t *out)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "place"));
    for (int i = 0; s && i < LIGHTS_PLACE_COUNT; i++) {
        if (strcmp(s, PLACE_NAMES[i]) == 0) {
            *out = (lights_place_t)i;
            return true;
        }
    }
    return false;
}

static const char *zone_arg(const cJSON *args)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "zone"));
    for (size_t i = 0; s && i < sizeof ZONES / sizeof ZONES[0]; i++) {
        if (strcmp(s, ZONES[i]) == 0) {
            return ZONES[i];
        }
    }
    return NULL;
}

// Ціле число key від 0 до max; -1, якщо його немає, воно дробове чи поза межами.
static int whole_arg(const cJSON *args, const char *key, int max)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(args, key);
    if (!cJSON_IsNumber(item)) {
        return -1;
    }
    double v = item->valuedouble;
    if (!(v >= 0 && v <= max) || v != floor(v)) {
        return -1;
    }
    return (int)v;
}

const char *lights_request(const char *name, const cJSON *args, lights_request_t *out)
{
    if (!lights_is_function(name)) {
        return "невідома функція";
    }
    lights_request_t req = {0};
    if (!place_arg(args, &req.place)) {
        return "place — лише outdoor";
    }
    if (strcmp(name, "get_lights") == 0) {
        snprintf(req.path, sizeof req.path, "/api/state");
    } else if (strcmp(name, "set_light") == 0) {
        const char *zone = zone_arg(args);
        if (!zone) {
            return "zone — all, front, middle чи back";
        }
        int level = whole_arg(args, "level", LIGHTS_MAX_LEVEL);
        if (level < 0) {
            return "level — ціле від 0 до 100";
        }
        req.post = true;
        snprintf(req.path, sizeof req.path, "/api/light?zone=%s&level=%d", zone, level);
    } else {
        int minutes = whole_arg(args, "minutes", LIGHTS_MAX_MINUTES);
        if (minutes < 0) {
            return "minutes — ціле від 0 до 240";
        }
        req.post = true;
        snprintf(req.path, sizeof req.path, "/api/timer?minutes=%d", minutes);
    }
    *out = req;
    return NULL;
}

char *lights_error(const char *message)
{
    cJSON *res = cJSON_CreateObject();
    if (!res) {
        return NULL;
    }
    cJSON_AddStringToObject(res, "error", message);
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}

// Ціле від 0 до 100 — рівень однієї Зони.
static bool level_ok(const cJSON *item)
{
    return cJSON_IsNumber(item) && item->valuedouble >= 0 && item->valuedouble <= LIGHTS_MAX_LEVEL &&
           item->valuedouble == floor(item->valuedouble);
}

static bool number_ok(const cJSON *item)
{
    return cJSON_IsNumber(item) && isfinite(item->valuedouble);
}

// Стан плати → результат. NULL — стан не той, що в контракті.
static cJSON *state_result(const cJSON *state)
{
    const cJSON *levels = cJSON_GetObjectItemCaseSensitive(state, "levels");
    const cJSON *all = cJSON_GetObjectItemCaseSensitive(levels, "all");
    const cJSON *timer = cJSON_GetObjectItemCaseSensitive(state, "timer_remaining_s");
    const cJSON *temp = cJSON_GetObjectItemCaseSensitive(state, "temperature_c");
    if (!cJSON_IsObject(levels) || !(cJSON_IsNull(all) || level_ok(all)) ||
        !(cJSON_IsNull(timer) || (number_ok(timer) && timer->valuedouble >= 0)) ||
        !(cJSON_IsNull(temp) || number_ok(temp))) {
        return NULL;
    }
    cJSON *res = cJSON_CreateObject();
    cJSON *out_levels = cJSON_AddObjectToObject(res, "levels");
    for (size_t i = 0; i < sizeof ZONES / sizeof ZONES[0]; i++) {
        const cJSON *level = cJSON_GetObjectItemCaseSensitive(levels, ZONES[i]);
        if (i == 0 && cJSON_IsNull(level)) {
            cJSON_AddNullToObject(out_levels, ZONES[i]);   // Зони світять по-різному
        } else if (level_ok(level)) {
            cJSON_AddNumberToObject(out_levels, ZONES[i], level->valuedouble);
        } else {
            cJSON_Delete(res);
            return NULL;
        }
    }
    if (cJSON_IsNull(timer)) {
        cJSON_AddNullToObject(res, "timer_remaining_min");
    } else {
        // Угору: таймер, що ще йде, не показує 0 хв.
        cJSON_AddNumberToObject(res, "timer_remaining_min", ceil(timer->valuedouble / 60.0));
    }
    if (cJSON_IsNull(temp)) {
        cJSON_AddNullToObject(res, "temperature_c");
    } else {
        cJSON_AddNumberToObject(res, "temperature_c", round(temp->valuedouble * 10.0) / 10.0);
    }
    return res;
}

char *lights_result(int status, const char *body, size_t len)
{
    cJSON *doc = body ? cJSON_ParseWithLength(body, len) : NULL;
    cJSON *res = NULL;
    if (status == 200 && cJSON_IsObject(doc)) {
        res = state_result(doc);
    } else if (status == 400 && cJSON_IsObject(doc)) {
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc, "error"));
        if (code) {
            char *out = lights_error(code);   // code живе в doc: спершу копія, потім Delete
            cJSON_Delete(doc);
            return out;
        }
    }
    cJSON_Delete(doc);
    if (!res) {
        return lights_error(NO_RESPONSE);
    }
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}
