#include "alarm_store.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "alarms";
static const char *NS = "alarms";

#define VERSION 1

// Як лежить у NVS. Версія й розмір відсіюють записи старого формату чи пошкоджені.
typedef struct {
    uint8_t version;
    alarm_record_t r;
} stored_t;

static void key_for(int id, char key[NVS_KEY_NAME_MAX_SIZE])
{
    snprintf(key, NVS_KEY_NAME_MAX_SIZE, "a%d", id);
}

bool alarm_store_save(const alarm_record_t *r)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "Не відкрився простір NVS: Будильник %d не переживе перезавантаження", r->id);
        return false;
    }
    stored_t s = {.version = VERSION, .r = *r};
    char key[NVS_KEY_NAME_MAX_SIZE];
    key_for(r->id, key);
    esp_err_t err = nvs_set_blob(h, key, &s, sizeof s);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Не записався Будильник %d: %s", r->id, esp_err_to_name(err));
    }
    return err == ESP_OK;
}

void alarm_store_erase(int id)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    char key[NVS_KEY_NAME_MAX_SIZE];
    key_for(id, key);
    if (nvs_erase_key(h, key) == ESP_OK) {   // ESP_ERR_NVS_NOT_FOUND — це Таймер або вже стерто
        nvs_commit(h);
        ESP_LOGI(TAG, "Стерто Будильник %d", id);
    }
    nvs_close(h);
}

static bool valid(const stored_t *s, size_t len, const char *key)
{
    if (len != sizeof *s || s->version != VERSION || s->r.id <= 0) {
        return false;
    }
    if (!memchr(s->r.label, 0, sizeof s->r.label) || !memchr(s->r.announcement, 0, sizeof s->r.announcement)) {
        return false;
    }
    char expected[NVS_KEY_NAME_MAX_SIZE];
    key_for(s->r.id, expected);
    return strcmp(expected, key) == 0;
}

int alarm_store_load(alarm_record_t *out, int max)
{
    // Спершу ключі, потім читання: стирати посеред обходу NVS не можна.
    enum { MAX_KEYS = 16 };
    char keys[MAX_KEYS][NVS_KEY_NAME_MAX_SIZE];
    int nkeys = 0;
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, NS, NVS_TYPE_ANY, &it);
    while (err == ESP_OK && nkeys < MAX_KEYS) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        strlcpy(keys[nkeys++], info.key, sizeof keys[0]);
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    if (nkeys == 0) {
        return 0;
    }

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return 0;
    }
    static stored_t s;   // ~0,6 КБ: не на стеку задачі
    int n = 0;
    bool erased = false;
    for (int i = 0; i < nkeys; i++) {
        size_t len = sizeof s;
        memset(&s, 0, sizeof s);
        esp_err_t e = nvs_get_blob(h, keys[i], &s, &len);
        if (e != ESP_OK || !valid(&s, len, keys[i]) || n >= max) {
            ESP_LOGW(TAG, "Відкидаю запис «%s»: %s", keys[i],
                     e != ESP_OK ? esp_err_to_name(e) : n >= max ? "забагато" : "пошкоджений");
            nvs_erase_key(h, keys[i]);
            erased = true;
            continue;
        }
        out[n++] = s.r;
    }
    if (erased) {
        nvs_commit(h);
    }
    nvs_close(h);
    return n;
}
