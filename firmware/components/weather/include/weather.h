// Прогноз погоди для дому: розбір відповіді Open-Meteo /v1/forecast і результат функції
// get_weather для моделі. Чиста логіка без мережі й ESP-IDF: HTTP-запит і кеш робить прошивка,
// тож тести збирають цей файл на комп'ютері. Формати — у .scratch/weather/spec.md.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WEATHER_DAYS 3   // сьогодні, завтра, післязавтра

// Поточна погода (Open-Meteo `current`). Значення — як прийшли, округлення — у weather_result.
typedef struct {
    bool known;              // false, якщо `current` немає або в ньому null
    double temp;             // °C
    double feels;            // °C, відчувається як
    double wind;             // м/с
    int code;                // код погоди WMO
} weather_now_t;

// Один день (Open-Meteo `daily`). Дата, код і температури обов'язкові; решта може бути відсутня.
typedef struct {
    char date[11];           // "РРРР-ММ-ДД", місцева дата
    int code;
    double t_min, t_max;     // °C
    bool has_precip_mm;
    double precip_mm;        // сума опадів за день
    bool has_precip_prob;
    int precip_prob;         // найбільша ймовірність опадів, %
    bool has_wind_max;
    double wind_max;         // м/с
} weather_day_t;

typedef struct {
    weather_now_t now;
    weather_day_t days[WEATHER_DAYS];
} weather_forecast_t;

// Розбирає відповідь Open-Meteo (len байтів, нуль у кінці не потрібен). false — не JSON, немає
// `daily`, менше WEATHER_DAYS днів або null чи не той тип в обов'язковому полі; тоді out не
// використовувати. Null у необов'язковому полі лише прибирає його з результату.
bool weather_parse(const char *json, size_t len, weather_forecast_t *out);

// Код погоди WMO українським словом: «хмарно», «слабкий сніг»… Невідомий код — «невідомо».
const char *weather_sky(int code);

// День із аргументів get_weather ({"day": 0..2}); -1, якщо day немає, він не ціле число
// або поза межами. args може бути NULL.
int weather_day_arg(const cJSON *args);

// Результат get_weather — JSON-рядок для моделі; звільнити cJSON_free(). NULL лише без пам'яті.
// day поза 0..WEATHER_DAYS-1 → {"error":"день від 0 до 2"}; forecast NULL (запит не вдався) →
// {"error":"сервіс погоди не відповідає"}.
char *weather_result(const weather_forecast_t *forecast, int day);

#ifdef __cplusplus
}
#endif
