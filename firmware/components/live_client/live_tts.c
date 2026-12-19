#include "live_tts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "live_core.h"
#include "live_heap.h"

static const char *TAG = "live_tts";

#define URL_FMT "wss://generativelanguage.googleapis.com/ws/" \
                "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=%s"
// Перевірено скриптом на Mac: з цією інструкцією модель читає текст слово в слово.
#define TTS_PROMPT "Ти озвучуєш текст для голосового пристрою. Прочитай текст користувача українською " \
                   "дослівно, жіночим голосом, з живою інтонацією. Нічого не додавай, не коментуй і не " \
                   "відповідай на нього."
#define OUT_BYTES_PER_MS 48   // 24 кГц × 2 байти

#define EV_SETUP BIT0
#define EV_DONE BIT1
#define EV_CLOSED BIT2

typedef struct {
    esp_websocket_client_handle_t ws;
    EventGroupHandle_t events;
    live_core_t core;
    const live_tts_config_t *cfg;
    char *rx;
    size_t rx_cap;
    uint8_t *pcm;
    size_t len, cap;
} tts_t;

static void on_core_event(void *ctx, const live_event_t *ev)
{
    tts_t *t = ctx;
    switch (ev->type) {
    case LIVE_EV_SETUP_DONE:
        xEventGroupSetBits(t->events, EV_SETUP);
        break;
    case LIVE_EV_AUDIO: {
        size_t n = ev->audio.len;
        if (t->len + n > t->cap) {
            n = t->cap - t->len;  // довше за max_ms — обрізаємо
        }
        if (t->cfg->on_audio) {
            if (n) {
                t->cfg->on_audio(t->cfg->ctx, ev->audio.pcm, n);
            }
        } else {
            memcpy(t->pcm + t->len, ev->audio.pcm, n);
        }
        t->len += n;
        break;
    }
    case LIVE_EV_REPLY_DONE:
        xEventGroupSetBits(t->events, EV_DONE);
        break;
    default:
        break;
    }
}

static char *build_setup(const live_tts_config_t *cfg)
{
    char model[96];
    snprintf(model, sizeof model, "models/%s", cfg->model);
    cJSON *root = cJSON_CreateObject();
    cJSON *setup = cJSON_AddObjectToObject(root, "setup");
    cJSON_AddStringToObject(setup, "model", model);
    cJSON *gen = cJSON_AddObjectToObject(setup, "generationConfig");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(gen, "responseModalities"), cJSON_CreateString("AUDIO"));
    cJSON *speech = cJSON_AddObjectToObject(gen, "speechConfig");
    cJSON *voice = cJSON_AddObjectToObject(cJSON_AddObjectToObject(speech, "voiceConfig"), "prebuiltVoiceConfig");
    cJSON_AddStringToObject(voice, "voiceName", cfg->voice);
    cJSON_AddStringToObject(speech, "languageCode", cfg->language);
    cJSON *part = cJSON_CreateObject();
    cJSON_AddStringToObject(part, "text", cfg->system_prompt ? cfg->system_prompt : TTS_PROMPT);
    cJSON_AddItemToArray(cJSON_AddArrayToObject(cJSON_AddObjectToObject(setup, "systemInstruction"), "parts"), part);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static char *build_text(const char *text)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(cJSON_AddObjectToObject(root, "realtimeInput"), "text", text);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static void on_ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    tts_t *t = arg;
    esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED: {
        live_heap_mark("Озвучення: TLS з'єднано");
        char *msg = build_setup(t->cfg);
        if (msg) {
            esp_websocket_client_send_text(t->ws, msg, strlen(msg), pdMS_TO_TICKS(5000));
        }
        free(msg);
        break;
    }
    case WEBSOCKET_EVENT_DATA:
        if (d->op_code == 0x08) {
            ESP_LOGD(TAG, "Кадр close: %.*s", d->data_len > 2 ? d->data_len - 2 : 0, d->data_ptr + 2);
            break;
        }
        if (d->op_code != 0x01 && d->op_code != 0x02 && d->op_code != 0x00) {
            break;
        }
        if ((size_t)d->payload_len + 1 > t->rx_cap) {
            char *p = heap_caps_realloc(t->rx, d->payload_len + 1, MALLOC_CAP_SPIRAM);
            if (!p) {
                break;
            }
            t->rx = p;
            t->rx_cap = d->payload_len + 1;
        }
        memcpy(t->rx + d->payload_offset, d->data_ptr, d->data_len);
        if (d->payload_offset + d->data_len >= d->payload_len) {
            t->rx[d->payload_len] = 0;
            live_core_handle_message(&t->core, t->rx, d->payload_len);
        }
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_ERROR:
    case WEBSOCKET_EVENT_CLOSED:
        xEventGroupSetBits(t->events, EV_CLOSED);
        break;
    default:
        break;
    }
}

esp_err_t live_tts_say(const live_tts_config_t *cfg, const char *text, uint8_t **pcm, size_t *len)
{
    *pcm = NULL;
    *len = 0;
    tts_t t = {.cfg = cfg};
    t.events = xEventGroupCreate();
    t.cap = (size_t)cfg->max_ms * OUT_BYTES_PER_MS;
    t.pcm = cfg->on_audio ? NULL : heap_caps_malloc(t.cap, MALLOC_CAP_SPIRAM);
    if (!t.events || (!cfg->on_audio && !t.pcm)) {
        vEventGroupDelete(t.events);
        free(t.pcm);
        return ESP_ERR_NO_MEM;
    }
    live_core_init(&t.core, NULL, on_core_event, &t);

    size_t url_len = strlen(URL_FMT) + strlen(cfg->api_key);
    char *url = malloc(url_len);
    snprintf(url, url_len, URL_FMT, cfg->api_key);
    esp_websocket_client_config_t ws_cfg = {
        .uri = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 16384,
        .task_stack = 6144,
        .network_timeout_ms = 10000,
        .disable_auto_reconnect = true,
    };
    live_heap_mark("Озвучення: старт");
    int64_t t0 = esp_timer_get_time();
    t.ws = esp_websocket_client_init(&ws_cfg);
    free(url);
    esp_err_t err = ESP_FAIL;
    if (t.ws) {
        esp_websocket_register_events(t.ws, WEBSOCKET_EVENT_ANY, on_ws_event, &t);
        if (esp_websocket_client_start(t.ws) == ESP_OK) {
            TickType_t limit = pdMS_TO_TICKS(cfg->timeout_ms);
            EventBits_t b = xEventGroupWaitBits(t.events, EV_SETUP | EV_CLOSED, pdFALSE, pdFALSE, limit);
            if (b & EV_SETUP) {
                char *msg = build_text(text);
                esp_websocket_client_send_text(t.ws, msg, strlen(msg), pdMS_TO_TICKS(5000));
                free(msg);
                b = xEventGroupWaitBits(t.events, EV_DONE | EV_CLOSED, pdFALSE, pdFALSE, limit);
                err = (b & EV_DONE) && t.len ? ESP_OK : ESP_FAIL;
            }
        }
        if (esp_websocket_client_is_connected(t.ws)) {
            esp_websocket_client_close(t.ws, pdMS_TO_TICKS(2000));
        } else {
            esp_websocket_client_stop(t.ws);
        }
        esp_websocket_client_destroy(t.ws);
    }
    live_heap_mark("Озвучення: кінець");
    free(t.rx);
    vEventGroupDelete(t.events);
    if (err == ESP_OK) {
        *pcm = t.pcm;   // з on_audio — NULL
        *len = t.len;
        ESP_LOGI(TAG, "Озвучено за %lld мс: %u мс звуку", (esp_timer_get_time() - t0) / 1000,
                 (unsigned)(t.len / OUT_BYTES_PER_MS));
    } else {
        free(t.pcm);
        ESP_LOGW(TAG, "Не вдалося озвучити (%lld мс)", (esp_timer_get_time() - t0) / 1000);
    }
    return err;
}
