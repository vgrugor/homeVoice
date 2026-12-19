// Див. lights_fetch.h.
#include "lights_fetch.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lights.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif
// Без адреси в secrets.h Світильник вважається не налаштованим.
#ifndef LIGHTS_OUTDOOR_URL
#define LIGHTS_OUTDOOR_URL NULL
#endif

static const char *TAG = "lights";

// Адреса плати для кожного Місця, напр. "http://192.168.1.202", без / у кінці.
static const char *const BASE_URLS[LIGHTS_PLACE_COUNT] = {
    [LIGHTS_OUTDOOR] = LIGHTS_OUTDOOR_URL,
};

#define BODY_MAX 512   // стан ~130 байтів; більше — щось не те
#define URL_MAX  128

// Тіло відповіді в body (BODY_MAX, нуль у кінці). Повертає довжину або -1.
static int download(const char *url, bool post, char *body, int *status)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = LIGHTS_TIMEOUT_MS,
        .buffer_size = 512,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return -1;
    }
    int len = -1;
    esp_err_t err = esp_http_client_open(client, 0);   // POST без тіла: параметри в URL
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Світло: не з'єдналась: %s", esp_err_to_name(err));
    } else if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGW(TAG, "Світло: немає заголовків відповіді");
    } else {
        *status = esp_http_client_get_status_code(client);
        len = 0;
        for (;;) {
            int n = esp_http_client_read(client, body + len, BODY_MAX - 1 - len);
            if (n < 0) {
                ESP_LOGW(TAG, "Світло: обрив під час читання");
                len = -1;
                break;
            }
            if (n == 0) {
                break;
            }
            len += n;
            if (len >= BODY_MAX - 1) {
                ESP_LOGW(TAG, "Світло: відповідь довша за %d байтів", BODY_MAX - 1);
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

char *lights_fetch_call(const char *name, const char *args_json)
{
    cJSON *args = args_json ? cJSON_Parse(args_json) : NULL;
    lights_request_t req;
    const char *invalid = lights_request(name, args, &req);
    cJSON_Delete(args);
    if (invalid) {
        return lights_error(invalid);
    }
    const char *base = BASE_URLS[req.place];
    if (!base) {
        ESP_LOGW(TAG, "Світло: немає адреси для %s у secrets.h", lights_place_name(req.place));
        return lights_error("світильник не налаштований");
    }
    char url[URL_MAX];
    snprintf(url, sizeof url, "%s%s", base, req.path);
    char *body = heap_caps_malloc(BODY_MAX, MALLOC_CAP_SPIRAM);
    if (!body) {
        ESP_LOGE(TAG, "Світло: немає пам'яті під відповідь");
        return lights_error("немає пам'яті");
    }
    int64_t t0 = esp_timer_get_time();
    int status = 0;
    int len = download(url, req.post, body, &status);
    long long ms = (esp_timer_get_time() - t0) / 1000;
    if (len < 0) {
        ESP_LOGW(TAG, "Світло: %s %s не вдався (%lld мс)", req.post ? "POST" : "GET", req.path, ms);
    } else {
        ESP_LOGI(TAG, "Світло: %s %s, HTTP %d, %lld мс: %.160s", req.post ? "POST" : "GET",
                 req.path, status, ms, body);
    }
    char *res = lights_result(status, len < 0 ? NULL : body, len < 0 ? 0 : (size_t)len);
    free(body);
    return res;
}
