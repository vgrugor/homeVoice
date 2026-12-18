#include "wakeword.h"

#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "model_path.h"

static const char *TAG = "wakeword";

static const esp_wn_iface_t *wn;
static model_iface_data_t *wn_data;
static int chunk;                 // відліків на один виклик detect (512, тобто 32 мс)
static wakeword_cb_t callback;
static void *callback_ctx;
static volatile bool enabled = true;
// Поріг спрацювання. WakeNet10 «Alexa» за замовчуванням має 0,60, але на платі за такого порогу
// частина звичайних «Alexa» не проходила; 0,50 впізнало всі записані спроби.
#define DETECT_THRESHOLD 0.50f

// Скільки тиші подати в модель, щоб стара фраза вийшла з її пам'яті (вікно WakeNet9 ~1,5 с).
#define RESET_SILENCE_MS 2000

// clean() у WakeNet9 з ESP-SR 2.6.2 падає (WakeNet10 не перевіряли — скидання тишею працює для обох) (LoadProhibited у dl_convq_queue_bzero) — і до
// першого detect, і після спрацювання. Тому стан скидаємо інакше: проганяємо крізь модель тишу.
static void clean_model(int16_t *buf)
{
    memset(buf, 0, chunk * sizeof(int16_t));
    for (int n = RESET_SILENCE_MS * AUDIO_MIC_RATE / 1000 / chunk; n > 0; n--) {
        wn->detect(wn_data, buf);
    }
}

static void wakeword_task(void *arg)
{
    int16_t *mic = heap_caps_malloc(AUDIO_MIC_CHUNK * sizeof(int16_t), MALLOC_CAP_INTERNAL);
    int16_t *buf = heap_caps_malloc(chunk * sizeof(int16_t), MALLOC_CAP_INTERNAL);
    int filled = 0;
    bool was_listening = false;
    // Статистика навантаження: скільки часу забирає detect на шматок 100 мс.
    int64_t busy_us = 0;
    int stat_chunks = 0;

    for (;;) {
        if (!enabled) {
            was_listening = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!was_listening) {
            // Почали слухати заново: старий звук у черзі й стан моделі — з минулого.
            clean_model(buf);
            audio_mic_flush();
            filled = 0;
            was_listening = true;
        }
        if (!audio_mic_read(mic, pdMS_TO_TICKS(500))) {
            continue;
        }
        if (audio_is_playing()) {
            // Мікрофон чує динамік. Після кінця звуку почнемо з чистого стану.
            was_listening = false;
            continue;
        }
        int64_t t0 = esp_timer_get_time();
        for (int i = 0; i < AUDIO_MIC_CHUNK;) {
            int take = AUDIO_MIC_CHUNK - i < chunk - filled ? AUDIO_MIC_CHUNK - i : chunk - filled;
            memcpy(buf + filled, mic + i, take * sizeof(int16_t));
            filled += take;
            i += take;
            if (filled < chunk) {
                continue;
            }
            filled = 0;
            if (wn->detect(wn_data, buf) == WAKENET_DETECTED) {
                ESP_LOGI(TAG, "Почуто «Alexa»");
                if (callback) {
                    callback(callback_ctx);
                }
                clean_model(buf);
                filled = 0;
                break;  // решту шматка мікрофона — геть: вона вже з тієї самої фрази
            }
        }
        busy_us += esp_timer_get_time() - t0;
        if (++stat_chunks == 600) {  // раз на хвилину
            ESP_LOGI(TAG, "Навантаження: %.1f %% одного ядра", busy_us / 600.0 / 1000.0);
            busy_us = 0;
            stat_chunks = 0;
        }
    }
}

static esp_err_t load_model(void)
{
    if (wn_data) {
        return ESP_OK;
    }
    srmodel_list_t *models = esp_srmodel_init("model");
    char *name = models ? esp_srmodel_filter(models, ESP_WN_PREFIX, "alexa") : NULL;
    if (!name) {
        ESP_LOGE(TAG, "Модель «Alexa» не знайдено в розділі model");
        return ESP_ERR_NOT_FOUND;
    }
    wn = esp_wn_handle_from_name(name);
    size_t free_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    wn_data = wn->create(name, DET_MODE_95);
    if (!wn_data) {
        return ESP_ERR_NO_MEM;
    }
    chunk = wn->get_samp_chunksize(wn_data);
    if (wn->get_samp_rate(wn_data) != AUDIO_MIC_RATE) {
        ESP_LOGE(TAG, "Модель хоче %d Гц, а мікрофон дає %d", wn->get_samp_rate(wn_data), AUDIO_MIC_RATE);
        return ESP_ERR_INVALID_STATE;
    }
    wn->set_det_threshold(wn_data, DETECT_THRESHOLD, 1);
    ESP_LOGI(TAG, "Модель %s: шматок %d відліків, поріг %.2f, PSRAM %u КБ", name, chunk,
             wn->get_det_threshold(wn_data, 1),
             (unsigned)((free_before - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)) / 1024));
    return ESP_OK;
}

int wakeword_detect_buffer(const int16_t *pcm, size_t samples)
{
    if (load_model() != ESP_OK) {
        return -1;
    }
    int16_t *buf = heap_caps_malloc(chunk * sizeof(int16_t), MALLOC_CAP_INTERNAL);
    clean_model(buf);
    int hits = 0;
    for (size_t off = 0; off + chunk <= samples; off += chunk) {
        memcpy(buf, pcm + off, chunk * sizeof(int16_t));
        if (wn->detect(wn_data, buf) == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "У записі «Alexa» на %u мс", (unsigned)(off * 1000 / AUDIO_MIC_RATE));
            hits++;
            clean_model(buf);
        }
    }
    free(buf);
    return hits;
}

esp_err_t wakeword_start(wakeword_cb_t on_wake, void *ctx)
{
    esp_err_t err = load_model();
    if (err != ESP_OK) {
        return err;
    }
    callback = on_wake;
    callback_ctx = ctx;
    // На другому ядрі: перше лишається Wi-Fi і LVGL.
    if (xTaskCreatePinnedToCore(wakeword_task, "wakeword", 8192, NULL, 5, NULL, 1) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void wakeword_set_threshold(float threshold)
{
    if (load_model() == ESP_OK) {
        wn->set_det_threshold(wn_data, threshold, 1);
    }
}

void wakeword_set_enabled(bool on)
{
    enabled = on;
}

bool wakeword_is_enabled(void)
{
    return enabled;
}
