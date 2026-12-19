// Світильники: функції get_lights, set_light і set_light_timer для моделі. Перевіряє аргументи,
// будує шлях запиту до HTTP API плати освітлення (TemperatureHttpClientAndLight) і перетворює її
// відповідь на результат для моделі. Чиста логіка без мережі й ESP-IDF: запит робить прошивка
// (main/lights_fetch.c), тож тести збирають цей файл на комп'ютері. Формати — у
// .scratch/lights/spec.md.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

// Місця зі Світильниками. Нове Місце (шафа-купе, "indoor") — новий рядок тут, у PLACE_NAMES
// у lights.c і адреса в main/lights_fetch.c.
typedef enum {
    LIGHTS_OUTDOOR,
    LIGHTS_PLACE_COUNT,
} lights_place_t;

#define LIGHTS_MAX_LEVEL   100   // %
#define LIGHTS_MAX_MINUTES 240   // таймер вимкнення; 0 скасовує

// Запит до плати: Місце, метод і шлях із параметрами, напр. "/api/light?zone=front&level=40".
typedef struct {
    lights_place_t place;
    bool post;               // false — GET
    char path[48];
} lights_request_t;

// Чи це одна з функцій світла.
bool lights_is_function(const char *name);

// Назва Місця, як у аргументі place: "outdoor".
const char *lights_place_name(lights_place_t place);

// Аргументи функції name → запит. NULL — усе гаразд, out заповнено; інакше текст помилки для
// моделі, а out не змінено. args може бути NULL (як {}).
const char *lights_request(const char *name, const cJSON *args, lights_request_t *out);

// {"error": message} — JSON-рядок для моделі; звільнити cJSON_free(). NULL лише без пам'яті.
char *lights_error(const char *message);

// Відповідь плати → результат для моделі; звільнити cJSON_free(). NULL лише без пам'яті.
// body NULL (запит не вдався) чи несподівана відповідь → {"error":"світильник не відповідає"};
// HTTP 400 з {"error": код} → {"error": код}; HTTP 200 зі станом → стан із timer_remaining_min.
char *lights_result(int status, const char *body, size_t len);

#ifdef __cplusplus
}
#endif
