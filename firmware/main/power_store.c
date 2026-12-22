#include "power_store.h"

#include <stdint.h>

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "power";
static const char *NS = "power";
static const char *KEY = "last";

#define VERSION 1

// Як лежить у NVS. Версія й розмір відсіюють записи старого формату чи пошкоджені.
typedef struct {
    int64_t version;   // 64 біти, щоб у записі не було випадкових байтів вирівнювання
    power_record_t r;
} stored_t;

bool power_store_save(const power_record_t *r)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        stored_t s = {.version = VERSION, .r = *r};
        err = nvs_set_blob(h, KEY, &s, sizeof s);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Не записалося Відключення: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool power_store_load(power_record_t *out)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {   // простору ще немає — Відключень не було
        return false;
    }
    stored_t s;
    size_t len = sizeof s;
    esp_err_t err = nvs_get_blob(h, KEY, &s, &len);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    if (err != ESP_OK || len != sizeof s || s.version != VERSION) {
        ESP_LOGW(TAG, "Запис про Відключення пошкоджений, починаю без нього");
        return false;
    }
    *out = s.r;
    return true;
}
