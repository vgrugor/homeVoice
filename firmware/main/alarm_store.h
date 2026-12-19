// Будильники в NVS (простір «alarms»), щоб пережити перезавантаження. Один запис — один
// Будильник, ключ «a<id>». Момент спрацювання — час UNIX, бо мілісекунди від старту після
// перезавантаження нічого не значать.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "timers.h"

#define ALARM_STORE_TEXT_LEN 512   // як synth_job_t.text: довше Оголошення однаково не озвучиться

typedef struct {
    int id;
    int64_t at;                          // час UNIX, секунди
    char label[TIMERS_LABEL_LEN];
    char announcement[ALARM_STORE_TEXT_LEN];
} alarm_record_t;

// Записати Будильник (новий або поверх старого з тим самим id). false — не вдалося.
bool alarm_store_save(const alarm_record_t *r);

// Стерти запис; немає такого — нічого не робить.
void alarm_store_erase(int id);

// Прочитати всі записи, не більше max. Пошкоджені стираються й не повертаються. Повертає кількість.
int alarm_store_load(alarm_record_t *out, int max);
