// Прогноз для дому з Open-Meteo: HTTPS-запит і кеш на 30 хв. Розбір і результат для моделі —
// у components/weather; тут лише мережа й час. Координати — з secrets.h (WEATHER_LAT, WEATHER_LON).
#pragma once

#include <stdbool.h>

#include "weather.h"

#define WEATHER_CACHE_MS   (30 * 60 * 1000)
#define WEATHER_TIMEOUT_MS 5000

// Прогноз: з кешу, якщо він молодший за WEATHER_CACHE_MS, інакше новий запит. false — запит
// не вдався (немає Wi-Fi, тайм-аут, HTTP не 200, відповідь не розібралась); тоді out не змінено.
// Блокує до WEATHER_TIMEOUT_MS; викликати із задачі, що має щонайменше 8 КБ стеку (TLS).
bool weather_fetch_get(weather_forecast_t *out);

// Назва місця з secrets.h (WEATHER_PLACE), для журналу й моделі.
const char *weather_fetch_place(void);
