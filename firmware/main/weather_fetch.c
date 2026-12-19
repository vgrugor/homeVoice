// Див. weather_fetch.h.
#include "weather_fetch.h"

#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "live_heap.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif
// Старий secrets.h без координат: центр Києва.
#ifndef WEATHER_LAT
#define WEATHER_LAT   "50.45"
#endif
#ifndef WEATHER_LON
#define WEATHER_LON   "30.52"
#endif
#ifndef WEATHER_PLACE
#define WEATHER_PLACE "Київ"
#endif

static const char *TAG = "weather";

#define WEATHER_HOST "https://api.open-meteo.com"
#define WEATHER_URL WEATHER_HOST "/v1/forecast?latitude=" WEATHER_LAT "&longitude=" WEATHER_LON \
    "&timezone=Europe%2FKyiv&forecast_days=3&wind_speed_unit=ms"                              \
    "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m"                 \
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum,"             \
    "precipitation_probability_max,wind_speed_10m_max"

#define BODY_MAX 4096   // відповідь ~1 КБ; більше — щось не те

static SemaphoreHandle_t lock;
static weather_forecast_t cached;
static int64_t cached_at_us;
static bool cached_valid;

const char *weather_fetch_place(void) { return WEATHER_PLACE; }

// Тіло відповіді в body (BODY_MAX, нуль у кінці). Повертає довжину або -1.
static int download(char *body, int *status)
{
    esp_http_client_config_t cfg = {
        .url = WEATHER_URL,
        .timeout_ms = WEATHER_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 1024,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return -1;
    }
    int len = -1;
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Погода: не з'єдналась: %s", esp_err_to_name(err));
    } else if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGW(TAG, "Погода: немає заголовків відповіді");
    } else {
        *status = esp_http_client_get_status_code(client);
        len = 0;
        for (;;) {
            int n = esp_http_client_read(client, body + len, BODY_MAX - 1 - len);
            if (n < 0) {
                ESP_LOGW(TAG, "Погода: обрив під час читання");
                len = -1;
                break;
            }
            if (n == 0) {
                break;
            }
            len += n;
            if (len >= BODY_MAX - 1) {
                ESP_LOGW(TAG, "Погода: відповідь довша за %d байтів", BODY_MAX - 1);
                len = -1;
                break;
            }
        }
        if (len >= 0) {
            body[len] = 0;
        }
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return len;
}

static bool fetch(weather_forecast_t *out)
{
    char *body = heap_caps_malloc(BODY_MAX, MALLOC_CAP_SPIRAM);
    if (!body) {
        ESP_LOGE(TAG, "Погода: немає пам'яті під відповідь");
        return false;
    }
    live_heap_mark("Погода: перед запитом");
    int64_t t0 = esp_timer_get_time();
    int status = 0;
    int len = download(body, &status);
    long long ms = (esp_timer_get_time() - t0) / 1000;
    live_heap_mark("Погода: після запиту");
    bool ok = false;
    if (len < 0) {
        ESP_LOGW(TAG, "Погода: запит не вдався (%lld мс)", ms);
    } else if (status != 200) {
        ESP_LOGW(TAG, "Погода: HTTP %d (%lld мс): %.120s", status, ms, body);
    } else if (!weather_parse(body, (size_t)len, out)) {
        ESP_LOGW(TAG, "Погода: не розібрала відповідь (%d байтів): %.120s", len, body);
    } else {
        ESP_LOGI(TAG, "Погода: запит, HTTP 200, %d байтів, %lld мс", len, ms);
        ok = true;
    }
    free(body);
    return ok;
}

bool weather_fetch_get(weather_forecast_t *out)
{
    if (!lock) {
        // Перший виклик іде з однієї задачі (worker), тож гонки на створенні немає.
        lock = xSemaphoreCreateMutex();
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool ok = true;
    static weather_forecast_t fresh;   // ~0,3 КБ: не на стеку; під lock
    if (cached_valid && now - cached_at_us < (int64_t)WEATHER_CACHE_MS * 1000) {
        ESP_LOGI(TAG, "Погода: з кешу (%lld с тому)", (now - cached_at_us) / 1000000);
    } else if (fetch(&fresh)) {
        cached = fresh;   // невдалий запит кеш не псує
        cached_valid = true;
        cached_at_us = esp_timer_get_time();
    } else {
        ok = false;
    }
    if (ok) {
        *out = cached;
    }
    xSemaphoreGive(lock);
    return ok;
}
