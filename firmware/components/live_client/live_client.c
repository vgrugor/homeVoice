#include "live_client.h"
#include "live_heap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "live";

#define URL_FMT "wss://generativelanguage.googleapis.com/ws/" \
                "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=%s"
#define SEND_TIMEOUT pdMS_TO_TICKS(5000)
#define RX_INITIAL 16384

static live_client_config_t cfg;
static live_core_t core;
static esp_websocket_client_handle_t ws;
static SemaphoreHandle_t lock;     // захищає ws і стан між задачами
static char model_name[48];
static volatile bool setup_done;
static volatile bool closing_by_us;
static volatile bool close_reported;
static live_close_t close_reason;  // з кадру close від сервера, якщо був

// Повідомлення сервера приходять шматками (payload_offset); збираємо їх у PSRAM.
static char *rx;
static size_t rx_cap;
static char *audio_msg;            // буфер одного повідомлення зі звуком мікрофона
static size_t audio_msg_cap;

static void clear_group(void);

static void report_closed(live_close_t why)
{
    if (close_reported) {
        return;
    }
    close_reported = true;
    setup_done = false;
    ESP_LOGI(TAG, "З'єднання закрито: %d", why);
    if (cfg.on_closed) {
        cfg.on_closed(cfg.ctx, why);
    }
}

static void on_core_event(void *ctx, const live_event_t *ev)
{
    if (ev->type == LIVE_EV_SETUP_DONE) {
        setup_done = true;
        ESP_LOGI(TAG, "Сесію відкрито (%s)", model_name);
    }
    cfg.on_event(cfg.ctx, ev);
}

static bool ensure_rx(size_t need)
{
    if (need <= rx_cap) {
        return true;
    }
    size_t cap = rx_cap ? rx_cap : RX_INITIAL;
    while (cap < need) {
        cap *= 2;
    }
    char *p = heap_caps_realloc(rx, cap, MALLOC_CAP_SPIRAM);
    if (!p) {
        return false;
    }
    rx = p;
    rx_cap = cap;
    return true;
}

static void on_ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED: {
        live_heap_mark("Сесія: TLS з'єднано");
        live_setup_t setup = {
            .model = model_name,
            .voice = cfg.voice,
            .language = cfg.language,
            .system_prompt = cfg.system_prompt,
            .function_declarations_json = cfg.function_declarations_json,
        };
        char *msg = live_build_setup(&setup);
        if (!msg || esp_websocket_client_send_text(ws, msg, strlen(msg), SEND_TIMEOUT) < 0) {
            ESP_LOGE(TAG, "Не вдалося надіслати setup");
        }
        free(msg);
        break;
    }
    case WEBSOCKET_EVENT_DATA:
        if (d->op_code == 0x08) {  // close: 2 байти коду, далі причина
            int code = d->data_len >= 2 ? ((uint8_t)d->data_ptr[0] << 8) | (uint8_t)d->data_ptr[1] : 1005;
            char reason[160] = "";
            if (d->data_len > 2) {
                snprintf(reason, sizeof(reason), "%.*s", d->data_len - 2, d->data_ptr + 2);
            }
            ESP_LOGW(TAG, "Сервер закрив з'єднання: %d %s", code, reason);
            close_reason = closing_by_us ? LIVE_CLOSE_NORMAL : live_classify_close(code, reason);
            break;
        }
        if (d->op_code != 0x01 && d->op_code != 0x02 && d->op_code != 0x00) {
            break;  // ping/pong
        }
        if (!ensure_rx((size_t)d->payload_len + 1)) {
            ESP_LOGE(TAG, "Немає пам'яті під повідомлення %d байтів", d->payload_len);
            break;
        }
        memcpy(rx + d->payload_offset, d->data_ptr, d->data_len);
        if (d->payload_offset + d->data_len >= d->payload_len) {
            rx[d->payload_len] = 0;
            if (live_core_handle_message(&core, rx, d->payload_len) != LIVE_OK) {
                ESP_LOGW(TAG, "Не розібрала повідомлення сервера (%d байтів)", d->payload_len);
            }
        }
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_ERROR:
    case WEBSOCKET_EVENT_CLOSED:
        report_closed(closing_by_us ? LIVE_CLOSE_NORMAL : close_reason);
        break;
    default:
        break;
    }
}

esp_err_t live_client_init(const live_client_config_t *config)
{
    cfg = *config;
    lock = xSemaphoreCreateMutex();
    live_core_init(&core, cfg.function_declarations_json, on_core_event, NULL);
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

static void destroy_ws(void)
{
    if (ws) {
        esp_websocket_client_destroy(ws);
        ws = NULL;
    }
}

esp_err_t live_client_connect(const char *model)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    destroy_ws();
    strlcpy(model_name, model, sizeof(model_name));
    setup_done = false;
    closing_by_us = false;
    close_reported = false;
    close_reason = LIVE_CLOSE_OTHER;
    live_core_init(&core, cfg.function_declarations_json, on_core_event, NULL);
    clear_group();   // відповіді недоговореної групи старій Сесії вже не потрібні

    size_t url_len = strlen(URL_FMT) + strlen(cfg.api_key);
    char *url = malloc(url_len);
    snprintf(url, url_len, URL_FMT, cfg.api_key);
    esp_websocket_client_config_t ws_cfg = {
        .uri = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 16384,
        .task_stack = 8192,
        .network_timeout_ms = 10000,
        .reconnect_timeout_ms = 10000,
        .disable_auto_reconnect = true,
    };
    ws = esp_websocket_client_init(&ws_cfg);
    free(url);
    esp_err_t err = ws ? ESP_OK : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, on_ws_event, NULL);
        err = esp_websocket_client_start(ws);
    }
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "Відкриваю Сесію з %s", model);
    return err;
}

void live_client_disconnect(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (ws) {
        closing_by_us = true;
        setup_done = false;
        if (esp_websocket_client_is_connected(ws)) {
            esp_websocket_client_close(ws, pdMS_TO_TICKS(2000));
        } else {
            esp_websocket_client_stop(ws);
        }
        destroy_ws();
    }
    xSemaphoreGive(lock);
    report_closed(LIVE_CLOSE_NORMAL);
}

bool live_client_ready(void)
{
    return setup_done && ws && esp_websocket_client_is_connected(ws);
}

static esp_err_t send_text(const char *msg, size_t len)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int sent = (ws && esp_websocket_client_is_connected(ws))
                   ? esp_websocket_client_send_text(ws, msg, len, SEND_TIMEOUT)
                   : -1;
    xSemaphoreGive(lock);
    return sent == (int)len ? ESP_OK : ESP_FAIL;
}

esp_err_t live_client_send_audio(const int16_t *pcm, size_t samples)
{
    size_t bytes = samples * sizeof(int16_t);
    size_t need = live_audio_message_size(bytes);
    if (need > audio_msg_cap) {
        char *p = heap_caps_realloc(audio_msg, need, MALLOC_CAP_SPIRAM);
        if (!p) {
            return ESP_ERR_NO_MEM;
        }
        audio_msg = p;
        audio_msg_cap = need;
    }
    size_t len = live_build_audio(audio_msg, audio_msg_cap, (const uint8_t *)pcm, bytes);
    return len ? send_text(audio_msg, len) : ESP_FAIL;
}

esp_err_t live_client_end_audio(void)
{
    static const char msg[] = "{\"realtimeInput\":{\"audioStreamEnd\":true}}";
    return send_text(msg, sizeof(msg) - 1);
}

// Відповіді на виклики поточного toolCall, доки не прийде останній (див. live_core.h).
#define MAX_GROUP 8
static struct {
    char *id, *name, *result;
    bool silent;
} group[MAX_GROUP];
static int group_n;

static void clear_group(void)
{
    for (int i = 0; i < group_n; i++) {
        free(group[i].id);
        free(group[i].name);
        free(group[i].result);
    }
    group_n = 0;
}

esp_err_t live_client_send_tool_response(const char *id, const char *name, const char *result_json,
                                         bool silent, bool respond, bool last)
{
    esp_err_t err = ESP_OK;
    if (respond) {
        if (group_n < MAX_GROUP) {
            group[group_n].id = strdup(id);
            group[group_n].name = strdup(name);
            group[group_n].result = strdup(result_json);
            group[group_n].silent = silent;
            group_n++;
        } else {
            ESP_LOGW(TAG, "Понад %d викликів в одному toolCall: відповідь на %s відкинуто", MAX_GROUP, name);
        }
    }
    if (!last || group_n == 0) {
        return ESP_OK;
    }
    live_tool_result_t items[MAX_GROUP];
    for (int i = 0; i < group_n; i++) {
        items[i] = (live_tool_result_t){group[i].id, group[i].name, group[i].result, group[i].silent};
    }
    bool complete = true;
    for (int i = 0; i < group_n; i++) {
        complete &= group[i].id && group[i].name && group[i].result;
    }
    char *msg = complete ? live_build_tool_responses(items, (size_t)group_n) : NULL;
    if (!msg) {
        err = ESP_ERR_NO_MEM;
    } else {
        err = send_text(msg, strlen(msg));
        free(msg);
    }
    clear_group();
    return err;
}
