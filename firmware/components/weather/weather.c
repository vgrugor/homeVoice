// Див. weather.h.
#include "weather.h"

#include <math.h>
#include <string.h>

typedef struct {
    int code;
    const char *sky;
} sky_t;

// Коди WMO, які дає Open-Meteo (таблиця «WMO Weather interpretation codes» у їхній документації).
static const sky_t SKIES[] = {
    {0, "ясно"},
    {1, "переважно ясно"},
    {2, "мінлива хмарність"},
    {3, "хмарно"},
    {45, "туман"}, {48, "туман"},
    {51, "мряка"}, {53, "мряка"}, {55, "мряка"},
    {56, "крижана мряка"}, {57, "крижана мряка"},
    {61, "слабкий дощ"}, {63, "дощ"}, {65, "сильний дощ"},
    {66, "крижаний дощ"}, {67, "крижаний дощ"},
    {71, "слабкий сніг"}, {73, "сніг"}, {75, "сильний сніг"},
    {77, "снігова крупа"},
    {80, "злива"}, {81, "злива"}, {82, "сильна злива"},
    {85, "снігопад"}, {86, "снігопад"},
    {95, "гроза"},
    {96, "гроза з градом"}, {99, "гроза з градом"},
};

static const char *DAY_NAMES[WEATHER_DAYS] = {"сьогодні", "завтра", "післязавтра"};

const char *weather_sky(int code)
{
    for (size_t i = 0; i < sizeof SKIES / sizeof SKIES[0]; i++) {
        if (SKIES[i].code == code) {
            return SKIES[i].sky;
        }
    }
    return "невідомо";
}

// i-й елемент масиву key в obj, якщо це число.
static bool number_at(const cJSON *obj, const char *key, int i, double *out)
{
    const cJSON *item = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(obj, key), i);
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) {
        return false;
    }
    *out = item->valuedouble;
    return true;
}

static bool number_field(const cJSON *obj, const char *key, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) {
        return false;
    }
    *out = item->valuedouble;
    return true;
}

static bool parse_now(const cJSON *cur, weather_now_t *now)
{
    double code;
    if (!cJSON_IsObject(cur) ||
        !number_field(cur, "temperature_2m", &now->temp) ||
        !number_field(cur, "apparent_temperature", &now->feels) ||
        !number_field(cur, "wind_speed_10m", &now->wind) ||
        !number_field(cur, "weather_code", &code)) {
        return false;
    }
    now->code = (int)code;
    return true;
}

static bool parse_day(const cJSON *daily, int i, weather_day_t *d)
{
    const cJSON *date = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(daily, "time"), i);
    const char *s = cJSON_GetStringValue(date);
    double code;
    if (!s || strlen(s) != 10 ||
        !number_at(daily, "weather_code", i, &code) ||
        !number_at(daily, "temperature_2m_min", i, &d->t_min) ||
        !number_at(daily, "temperature_2m_max", i, &d->t_max)) {
        return false;
    }
    memcpy(d->date, s, sizeof d->date);
    d->code = (int)code;
    double prob;
    d->has_precip_mm = number_at(daily, "precipitation_sum", i, &d->precip_mm);
    d->has_precip_prob = number_at(daily, "precipitation_probability_max", i, &prob);
    d->precip_prob = d->has_precip_prob ? (int)lround(prob) : 0;
    d->has_wind_max = number_at(daily, "wind_speed_10m_max", i, &d->wind_max);
    return true;
}

bool weather_parse(const char *json, size_t len, weather_forecast_t *out)
{
    if (!json || !out) {
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) {
        return false;
    }
    memset(out, 0, sizeof *out);
    bool ok = true;
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    if (!cJSON_IsObject(daily)) {
        ok = false;
    }
    for (int i = 0; ok && i < WEATHER_DAYS; i++) {
        ok = parse_day(daily, i, &out->days[i]);
    }
    if (ok) {
        out->now.known = parse_now(cJSON_GetObjectItemCaseSensitive(root, "current"), &out->now);
    }
    cJSON_Delete(root);
    return ok;
}

int weather_day_arg(const cJSON *args)
{
    const cJSON *day = cJSON_GetObjectItemCaseSensitive(args, "day");
    if (!cJSON_IsNumber(day)) {
        return -1;
    }
    double v = day->valuedouble;
    if (!(v >= 0 && v < WEATHER_DAYS) || v != floor(v)) {
        return -1;
    }
    return (int)v;
}

// Ціле, округлене від нуля: −0,4 → 0, −0,5 → −1.
static double whole(double v) { return (double)lround(v); }

static double tenths(double v) { return round(v * 10.0) / 10.0; }

char *weather_result(const weather_forecast_t *forecast, int day)
{
    cJSON *res = cJSON_CreateObject();
    if (!res) {
        return NULL;
    }
    if (day < 0 || day >= WEATHER_DAYS) {
        cJSON_AddStringToObject(res, "error", "день від 0 до 2");
    } else if (!forecast) {
        cJSON_AddStringToObject(res, "error", "сервіс погоди не відповідає");
    } else {
        const weather_day_t *d = &forecast->days[day];
        cJSON_AddStringToObject(res, "day", DAY_NAMES[day]);
        cJSON_AddStringToObject(res, "date", d->date);
        if (day == 0 && forecast->now.known) {
            const weather_now_t *n = &forecast->now;
            cJSON *now = cJSON_AddObjectToObject(res, "now");
            cJSON_AddNumberToObject(now, "temp", whole(n->temp));
            cJSON_AddNumberToObject(now, "feels", whole(n->feels));
            cJSON_AddStringToObject(now, "sky", weather_sky(n->code));
            cJSON_AddNumberToObject(now, "wind", whole(n->wind));
        }
        cJSON_AddNumberToObject(res, "min", whole(d->t_min));
        cJSON_AddNumberToObject(res, "max", whole(d->t_max));
        cJSON_AddStringToObject(res, "sky", weather_sky(d->code));
        if (d->has_precip_prob) {
            cJSON_AddNumberToObject(res, "precip_prob", d->precip_prob);
        }
        if (d->has_precip_mm) {
            cJSON_AddNumberToObject(res, "precip_mm", tenths(d->precip_mm));
        }
        if (d->has_wind_max) {
            cJSON_AddNumberToObject(res, "wind_max", whole(d->wind_max));
        }
    }
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}
