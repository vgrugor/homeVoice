// Світильники: HTTP-запит до плати освітлення за функцією моделі. Перевірка аргументів, шлях
// запиту й результат — у components/lights; тут лише мережа. Адреси плат — із secrets.h
// (LIGHTS_OUTDOOR_URL). Кешу немає: стан змінюється й зі сторінки плати.
#pragma once

#define LIGHTS_TIMEOUT_MS 3000

// Виконує функцію світла name з аргументами args_json (рядок JSON від моделі; зламаний — як {}).
// Повертає результат для моделі — JSON-рядок; звільнити cJSON_free(). NULL лише без пам'яті.
// Блокує до LIGHTS_TIMEOUT_MS; викликати з однієї задачі (worker).
char *lights_fetch_call(const char *name, const char *args_json);
