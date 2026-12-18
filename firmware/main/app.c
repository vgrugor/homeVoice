// Асистент: події від Слова активації, Gemini Live, програвача й годинника йдуть у машину
// станів (components/conversation), а її дії виконуються тут.
//
// Задачі й те, що вони роблять із машиною (усі виклики машини — під conv_lock):
// - wakeword: «Alexa» → CONV_EV_WAKE_WORD;
// - WebSocket (live_client): події Gemini Live → CONV_EV_*; звук Відповіді йде в динамік
//   просто тут, у дії CONV_ACT_PLAY_AUDIO;
// - worker: годинник (conv_tick), «програвач дограв» і всі дії, що чіпають з'єднання
//   (відкрити, закрити, «звуку більше не буде», відповіді на виклики функцій). Їх не можна
//   виконувати з задачі WebSocket: закриття з'єднання з його ж задачі неможливе;
// - mic: звук мікрофона на сервер, а поки з'єднання відкривається — у PSRAM наперед.
#include "app.h"

#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "conversation.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live_client.h"
#include "net.h"
#include "wakeword.h"

static const char *TAG = "app";

#define TICK_MS 20
// Звук, записаний наперед, поки відкривається Сесія (2–6 с на слабкому Wi-Fi).
#define BACKLOG_CHUNKS (CONV_MAX_UTTERANCE_MS / 100)

static const app_phrases_t *ph;
static conv_t conv;
static SemaphoreHandle_t conv_lock;
static volatile bool mic_on;         // дія CONV_ACT_MIC_STREAM
static volatile bool expect_done;    // у програвач щось поставлено, чекаємо, поки дограє
static int64_t wake_at;              // для журналу затримок
static int64_t speech_end_at;

// ---------------------------------------------------------------- черга задачі worker

typedef enum { CMD_CONNECT, CMD_DISCONNECT, CMD_END_AUDIO, CMD_TOOL } cmd_type_t;

typedef struct {
    cmd_type_t type;
    bool silent;
    char model[32];
    char id[48];
    char name[32];
    char args[160];
} cmd_t;

static QueueHandle_t cmds;

static void post(const cmd_t *cmd)
{
    if (xQueueSend(cmds, cmd, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGE(TAG, "Черга команд переповнена, команду %d втрачено", cmd->type);
    }
}

// ---------------------------------------------------------------- дії машини

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const pcm_clip_t *phrase_clip(conv_phrase_t p)
{
    switch (p) {
    case CONV_PHRASE_LISTEN: return &ph->listen[esp_random() % 3];
    case CONV_PHRASE_HEARD: return &ph->heard[esp_random() % 3];
    case CONV_PHRASE_NOT_HEARD: return &ph->not_heard;
    case CONV_PHRASE_NO_CONNECTION: return &ph->no_connection;
    case CONV_PHRASE_QUOTA: return &ph->quota;
    }
    return &ph->no_connection;
}

static void on_action(void *ctx, const conv_action_t *a)
{
    switch (a->type) {
    case CONV_ACT_SHOW_IDLE:
        display_show_idle();
        break;
    case CONV_ACT_SHOW_PHASE:
        display_show_phase((ui_phase_t)a->phase);  // порядок Станів однаковий
        break;
    case CONV_ACT_WAKE_WORD:
        wakeword_set_enabled(a->on);
        break;
    case CONV_ACT_PLAY_PHRASE: {
        const pcm_clip_t *clip = phrase_clip(a->phrase);
        audio_play(clip->pcm, clip->len, portMAX_DELAY);
        expect_done = true;
        break;
    }
    case CONV_ACT_PLAY_AUDIO:
        if (speech_end_at) {
            ESP_LOGI(TAG, "Перший звук Відповіді через %lld мс після кінця фрази",
                     (esp_timer_get_time() - speech_end_at) / 1000);
            speech_end_at = 0;
        }
        audio_play(a->audio.pcm, a->audio.len, portMAX_DELAY);
        expect_done = true;
        break;
    case CONV_ACT_MIC_STREAM:
        mic_on = a->on;
        break;
    case CONV_ACT_END_AUDIO_STREAM:
        post(&(cmd_t){.type = CMD_END_AUDIO});
        break;
    case CONV_ACT_CONNECT: {
        cmd_t cmd = {.type = CMD_CONNECT};
        strlcpy(cmd.model, a->model, sizeof(cmd.model));
        ESP_LOGI(TAG, "Сигнал Wi-Fi: %d дБм", net_rssi());
        post(&cmd);
        break;
    }
    case CONV_ACT_DISCONNECT:
        post(&(cmd_t){.type = CMD_DISCONNECT});
        break;
    }
}

static void handle(const conv_event_t *e)
{
    xSemaphoreTake(conv_lock, portMAX_DELAY);
    conv_handle(&conv, e, now_ms());
    xSemaphoreGive(conv_lock);
}

static void handle_simple(conv_event_type_t type)
{
    handle(&(conv_event_t){.type = type});
}

// ---------------------------------------------------------------- події

static void on_wake(void *ctx)
{
    wake_at = esp_timer_get_time();
    handle_simple(CONV_EV_WAKE_WORD);
}

static void on_live_event(void *ctx, const live_event_t *ev)
{
    switch (ev->type) {
    case LIVE_EV_SETUP_DONE:
        if (wake_at) {
            ESP_LOGI(TAG, "Сесія готова через %lld мс після «Alexa»", (esp_timer_get_time() - wake_at) / 1000);
        }
        handle_simple(CONV_EV_LIVE_READY);
        break;
    case LIVE_EV_SPEECH_STARTED:
        handle_simple(CONV_EV_SPEECH_STARTED);
        break;
    case LIVE_EV_SPEECH_ENDED:
        speech_end_at = esp_timer_get_time();
        handle_simple(CONV_EV_SPEECH_ENDED);
        break;
    case LIVE_EV_HEARD_TEXT:
        ESP_LOGI(TAG, "Почула: %s", ev->text.text);
        break;
    case LIVE_EV_SAID_TEXT:
        ESP_LOGI(TAG, "Каже: %s", ev->text.text);
        break;
    case LIVE_EV_AUDIO:
        handle(&(conv_event_t){.type = CONV_EV_AUDIO, .audio = {ev->audio.pcm, ev->audio.len}});
        break;
    case LIVE_EV_TOOL_CALL: {
        cmd_t cmd = {.type = CMD_TOOL, .silent = ev->tool_call.silent};
        strlcpy(cmd.id, ev->tool_call.id ? ev->tool_call.id : "", sizeof(cmd.id));
        strlcpy(cmd.name, ev->tool_call.name, sizeof(cmd.name));
        strlcpy(cmd.args, ev->tool_call.args_json ? ev->tool_call.args_json : "{}", sizeof(cmd.args));
        post(&cmd);
        break;
    }
    case LIVE_EV_REPLY_DONE:
        handle_simple(CONV_EV_REPLY_DONE);
        break;
    }
}

static void on_live_closed(void *ctx, live_close_t why)
{
    handle(&(conv_event_t){.type = CONV_EV_CLOSED, .close = why});
}

// ---------------------------------------------------------------- виклики функцій

static const char *EMOTIONS[] = {"neutral", "happy", "sad", "surprised", "thinking", "sleepy", "confused"};

// Поки що справжня лише show_emotion; таймери й show_text — у наступних зрізах.
static void run_tool(const cmd_t *call)
{
    ESP_LOGI(TAG, "Функція %s(%s)", call->name, call->args);
    const char *result = "{\"result\":\"ще не вмію\"}";
    if (strcmp(call->name, "show_emotion") == 0) {
        for (int i = 0; i < UI_EMOTION_COUNT; i++) {
            char needle[32];
            snprintf(needle, sizeof(needle), "\"%s\"", EMOTIONS[i]);
            if (strstr(call->args, needle)) {
                display_show_emotion((ui_emotion_t)i);
                result = "{\"result\":\"ok\"}";
            }
        }
    }
    live_client_send_tool_response(call->id, call->name, result, call->silent);
}

// ---------------------------------------------------------------- задачі

static void worker_task(void *arg)
{
    cmd_t cmd;
    for (;;) {
        while (xQueueReceive(cmds, &cmd, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
            switch (cmd.type) {
            case CMD_CONNECT:
                live_client_connect(cmd.model);
                break;
            case CMD_DISCONNECT:
                live_client_disconnect();
                break;
            case CMD_END_AUDIO:
                live_client_end_audio();
                break;
            case CMD_TOOL:
                run_tool(&cmd);
                break;
            }
        }
        if (expect_done && !audio_is_playing()) {
            expect_done = false;
            handle_simple(CONV_EV_PLAYBACK_DONE);
        }
        xSemaphoreTake(conv_lock, portMAX_DELAY);
        conv_tick(&conv, now_ms());
        xSemaphoreGive(conv_lock);
    }
}

static void mic_task(void *arg)
{
    int16_t *backlog = heap_caps_malloc(BACKLOG_CHUNKS * AUDIO_MIC_CHUNK * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    static int16_t chunk[AUDIO_MIC_CHUNK];
    int backlog_count = 0;
    bool recording = false;
    for (;;) {
        // Записувати наперед: «Слухаю» відзвучало, а з'єднання ще відкривається.
        xSemaphoreTake(conv_lock, portMAX_DELAY);
        bool ahead = conv.state == CONV_CUE_LISTEN && conv.cue_done;
        xSemaphoreGive(conv_lock);
        bool streaming = mic_on;
        if (!ahead && !streaming) {
            recording = false;
            backlog_count = 0;
            vTaskDelay(pdMS_TO_TICKS(TICK_MS));
            continue;
        }
        if (!recording) {
            audio_mic_flush();  // у черзі — «Слухаю» з динаміка або звук до Слова активації
            recording = true;
        }
        if (!audio_mic_read(chunk, pdMS_TO_TICKS(500))) {
            continue;
        }
        if (streaming && live_client_ready()) {
            if (backlog_count) {
                ESP_LOGI(TAG, "Надсилаю %d мс звуку, записаного наперед", backlog_count * 100);
                for (int i = 0; i < backlog_count; i++) {
                    live_client_send_audio(backlog + i * AUDIO_MIC_CHUNK, AUDIO_MIC_CHUNK);
                }
                backlog_count = 0;
            }
            live_client_send_audio(chunk, AUDIO_MIC_CHUNK);
        } else if (backlog && backlog_count < BACKLOG_CHUNKS) {
            memcpy(backlog + backlog_count * AUDIO_MIC_CHUNK, chunk, sizeof(chunk));
            backlog_count++;
        }
    }
}

void app_run(const app_phrases_t *phrases, const live_client_config_t *client)
{
    ph = phrases;
    conv_lock = xSemaphoreCreateMutex();
    cmds = xQueueCreate(16, sizeof(cmd_t));

    conv_config_t conv_cfg = {
        .primary_model = "gemini-3.8-live",
        .fallback_model = "gemini-4-live",
        .on_action = on_action,
    };
    conv_init(&conv, &conv_cfg);

    live_client_config_t cfg = *client;
    cfg.on_event = on_live_event;
    cfg.on_closed = on_live_closed;
    cfg.ctx = NULL;
    if (live_client_init(&cfg) != ESP_OK || wakeword_start(on_wake, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Асистент не запустився");
        return;
    }
    xTaskCreate(worker_task, "worker", 6144, NULL, 6, NULL);
    xTaskCreate(mic_task, "mic_up", 4096, NULL, 6, NULL);
    ESP_LOGI(TAG, "Готова. Скажи «Alexa»");
}
