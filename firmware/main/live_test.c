#include "live_test.h"

#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "live_client.h"
#include "net.h"
#include "wakeword.h"

static const char *TAG = "live_test";

static const char *MODELS[] = {"gemini-3.8-live", "gemini-4-live"};  // основна й резервна

#define EV_SETUP BIT0
#define EV_SPEECH_STARTED BIT1
#define EV_SPEECH_ENDED BIT2
#define EV_REPLY_DONE BIT3
#define EV_CLOSED BIT4
#define EV_AUDIO BIT5

#define CONNECT_TIMEOUT_MS 10000
#define NO_SPEECH_MS 5000
#define UTTERANCE_MS 15000
#define REPLY_STALL_MS 20000

typedef struct {
    char id[48];
    char name[32];
    char args[160];
    bool silent;
} tool_call_t;

static EventGroupHandle_t events;
static QueueHandle_t tool_calls;
static SemaphoreHandle_t wake_sem;
static volatile live_close_t close_why;
static volatile int64_t last_activity_us;
static const live_test_phrases_t *ph;

static void play(const pcm_clip_t *clip)
{
    audio_play(clip->pcm, clip->len, portMAX_DELAY);
    audio_play_wait(pdMS_TO_TICKS(10000));
}

// --- Події з задачі WebSocket ---

static void on_event(void *ctx, const live_event_t *ev)
{
    last_activity_us = esp_timer_get_time();
    switch (ev->type) {
    case LIVE_EV_SETUP_DONE:
        xEventGroupSetBits(events, EV_SETUP);
        break;
    case LIVE_EV_SPEECH_STARTED:
        xEventGroupSetBits(events, EV_SPEECH_STARTED);
        break;
    case LIVE_EV_SPEECH_ENDED:
        xEventGroupSetBits(events, EV_SPEECH_ENDED);
        break;
    case LIVE_EV_HEARD_TEXT:
        ESP_LOGI(TAG, "Почула: %s", ev->text.text);
        break;
    case LIVE_EV_SAID_TEXT:
        ESP_LOGI(TAG, "Каже: %s", ev->text.text);
        break;
    case LIVE_EV_AUDIO:
        xEventGroupSetBits(events, EV_AUDIO);
        int64_t t = esp_timer_get_time();
        ESP_LOGD(TAG, "Звук %u байтів", (unsigned)ev->audio.len);
        audio_play(ev->audio.pcm, ev->audio.len, portMAX_DELAY);
        if (esp_timer_get_time() - t > 200000) {
            ESP_LOGW(TAG, "Динамік приймав шматок %lld мс (буфер повний)", (esp_timer_get_time() - t) / 1000);
        }
        break;
    case LIVE_EV_TOOL_CALL: {
        // Відповідати серверу звідси не можна (це задача WebSocket) — передаємо в головну.
        tool_call_t call = {.silent = ev->tool_call.silent};
        strlcpy(call.id, ev->tool_call.id ? ev->tool_call.id : "", sizeof(call.id));
        strlcpy(call.name, ev->tool_call.name, sizeof(call.name));
        strlcpy(call.args, ev->tool_call.args_json ? ev->tool_call.args_json : "{}", sizeof(call.args));
        xQueueSend(tool_calls, &call, 0);
        break;
    }
    case LIVE_EV_REPLY_DONE:
        xEventGroupSetBits(events, EV_REPLY_DONE);
        break;
    }
}

static void on_closed(void *ctx, live_close_t why)
{
    close_why = why;
    xEventGroupSetBits(events, EV_CLOSED);
}

static void on_wake(void *ctx)
{
    xSemaphoreGive(wake_sem);
}

// --- Головна задача ---

static const char *EMOTIONS[] = {"neutral", "happy", "sad", "surprised", "thinking", "sleepy", "confused"};

static void handle_tool_calls(void)
{
    tool_call_t call;
    while (xQueueReceive(tool_calls, &call, 0) == pdTRUE) {
        ESP_LOGI(TAG, "Функція %s(%s)", call.name, call.args);
        const char *result = "{\"result\":\"ще не вмію\"}";
        if (strcmp(call.name, "show_emotion") == 0) {
            for (int i = 0; i < UI_EMOTION_COUNT; i++) {
                char needle[32];
                snprintf(needle, sizeof(needle), "\"%s\"", EMOTIONS[i]);
                if (strstr(call.args, needle)) {
                    display_show_emotion((ui_emotion_t)i);
                    result = "{\"result\":\"ok\"}";
                }
            }
        }
        live_client_send_tool_response(call.id, call.name, result, call.silent);
    }
}

static EventBits_t wait_bits(EventBits_t bits, int ms)
{
    return xEventGroupWaitBits(events, bits, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms));
}

// Звук, записаний до того, як Сесія готова (TLS і setup тривають 2–5 с, а людина вже говорить).
#define BACKLOG_CHUNKS (UTTERANCE_MS / 100)
static int16_t *backlog;
static int backlog_count;

static void record_backlog(void)
{
    if (backlog_count < BACKLOG_CHUNKS &&
        audio_mic_read(backlog + backlog_count * AUDIO_MIC_CHUNK, pdMS_TO_TICKS(200))) {
        backlog_count++;
    }
}

// Чекати Сесію, а тим часом записувати звук. При перевантаженні — одна спроба з резервною моделлю.
// Перше з'єднання вже відкрите (live_client_connect викликано одразу після «Alexa»).
static bool open_session(void)
{
    for (int m = 0; m < 2; m++) {
        if (m > 0) {
            xEventGroupClearBits(events, 0xFF);
            if (live_client_connect(MODELS[m]) != ESP_OK) {
                return false;
            }
        }
        int64_t until = esp_timer_get_time() + CONNECT_TIMEOUT_MS * 1000LL;
        EventBits_t b = 0;
        while (!(b & (EV_SETUP | EV_CLOSED)) && esp_timer_get_time() < until) {
            record_backlog();
            b = xEventGroupGetBits(events);
        }
        if (b & EV_SETUP) {
            return true;
        }
        if (!(b & EV_CLOSED)) {
            ESP_LOGW(TAG, "Сервер не відповів за %d с", CONNECT_TIMEOUT_MS / 1000);
            close_why = LIVE_CLOSE_OTHER;
        }
        live_client_disconnect();
        if (close_why != LIVE_CLOSE_OVERLOADED) {
            return false;
        }
        ESP_LOGW(TAG, "%s перевантажена, пробую резервну", MODELS[m]);
    }
    return false;
}

static void fail(void)
{
    display_show_emotion(close_why == LIVE_CLOSE_QUOTA ? UI_EMOTION_SLEEPY : UI_EMOTION_SAD);
    play(close_why == LIVE_CLOSE_QUOTA ? &ph->quota : &ph->no_connection);
}

static void one_utterance(void)
{
    if (!net_connected()) {
        ESP_LOGW(TAG, "Немає Wi-Fi");
        close_why = LIVE_CLOSE_OTHER;
        fail();
        return;
    }
    int64_t t0 = esp_timer_get_time();
    ESP_LOGI(TAG, "Сигнал Wi-Fi: %d дБм", net_rssi());
    xEventGroupClearBits(events, 0xFF);
    live_client_connect(MODELS[0]);  // з'єднання відкривається, поки звучить «Слухаю»
    display_show_phase(UI_PHASE_LISTENING);
    play(&ph->listen);
    audio_mic_flush();               // далі мікрофон чує вже людину, а не «Слухаю»
    backlog_count = 0;
    if (!open_session()) {
        fail();
        return;
    }
    ESP_LOGI(TAG, "Сесія готова за %lld мс після «Alexa»; до того записано %d мс звуку",
             (esp_timer_get_time() - t0) / 1000, backlog_count * 100);
    for (int i = 0; i < backlog_count; i++) {
        live_client_send_audio(backlog + i * AUDIO_MIC_CHUNK, AUDIO_MIC_CHUNK);
    }

    // Звернення: шлемо звук, поки сервер не скаже, що фраза скінчилась.
    static int16_t chunk[AUDIO_MIC_CHUNK];
    int sent_chunks = backlog_count;
    int64_t start = esp_timer_get_time() - backlog_count * 100000LL;
    bool heard = false;
    for (;;) {
        EventBits_t b = xEventGroupGetBits(events);
        int elapsed = (int)((esp_timer_get_time() - start) / 1000);
        if (b & EV_CLOSED) {
            fail();
            return;
        }
        if (b & EV_SPEECH_ENDED) {
            heard = true;
            break;
        }
        // Без мови: 5 с від кінця «Слухаю», але не менше 3 с після того, як Сесія готова.
        if (!(b & EV_SPEECH_STARTED) && elapsed > NO_SPEECH_MS &&
            elapsed > backlog_count * 100 + 3000) {
            break;
        }
        if (elapsed > UTTERANCE_MS) {
            heard = true;
            break;
        }
        if (audio_mic_read(chunk, pdMS_TO_TICKS(500))) {
            if (live_client_send_audio(chunk, AUDIO_MIC_CHUNK) != ESP_OK) {
                ESP_LOGW(TAG, "Не вдалося надіслати звук");
            }
            sent_chunks++;
        }
    }
    live_client_end_audio();
    ESP_LOGI(TAG, "Надіслано %d мс звуку, сервер %s мову", sent_chunks * 100,
             (xEventGroupGetBits(events) & EV_SPEECH_STARTED) ? "почув" : "не почув");
    if (!heard) {
        ESP_LOGW(TAG, "Не почула мови за %d с", NO_SPEECH_MS / 1000);
        live_client_disconnect();
        display_show_emotion(UI_EMOTION_CONFUSED);
        play(&ph->not_heard);
        return;
    }
    int64_t spoken = esp_timer_get_time();
    // Сервер міг почати відповідати ще до того, як ми це помітили: тоді «Почула» вже зайве.
    if (!(xEventGroupGetBits(events) & EV_AUDIO)) {
        play(&ph->heard);
    }
    display_show_phase(UI_PHASE_THINKING);

    // Відповідь: звук іде в динамік просто з задачі WebSocket.
    last_activity_us = esp_timer_get_time();
    bool speaking = false;
    for (;;) {
        handle_tool_calls();
        // Чекати лише кінця або обриву: EV_AUDIO лишається встановленим, і очікування на нього
        // поверталося б миттєво — цикл забирав би все ядро (сторожовий таймер, ривки звуку).
        EventBits_t b = wait_bits(EV_REPLY_DONE | EV_CLOSED, 100);
        if ((xEventGroupGetBits(events) & EV_AUDIO) && !speaking) {
            speaking = true;
            ESP_LOGI(TAG, "Перший звук відповіді через %lld мс після кінця фрази",
                     (esp_timer_get_time() - spoken) / 1000);
            display_show_phase(UI_PHASE_SPEAKING);
        }
        if (b & EV_REPLY_DONE) {
            handle_tool_calls();
            break;
        }
        if (b & EV_CLOSED) {
            audio_play_wait(pdMS_TO_TICKS(30000));
            fail();
            return;
        }
        if (esp_timer_get_time() - last_activity_us > REPLY_STALL_MS * 1000LL) {
            ESP_LOGW(TAG, "Сервер замовк посеред відповіді");
            live_client_disconnect();
            close_why = LIVE_CLOSE_OTHER;
            fail();
            return;
        }
    }
    audio_play_wait(pdMS_TO_TICKS(60000));
    live_client_disconnect();
}

void live_test_run(const live_test_phrases_t *phrases, const live_client_config_t *client)
{
    ph = phrases;
    live_client_config_t cfg = *client;
    cfg.on_event = on_event;
    cfg.on_closed = on_closed;
    cfg.ctx = NULL;
    if (live_client_init(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "Клієнт Gemini Live не запустився");
        return;
    }
    events = xEventGroupCreate();
    tool_calls = xQueueCreate(8, sizeof(tool_call_t));
    wake_sem = xSemaphoreCreateBinary();
    backlog = heap_caps_malloc(BACKLOG_CHUNKS * AUDIO_MIC_CHUNK * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (wakeword_start(on_wake, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Слово активації не запустилося");
        return;
    }
    ESP_LOGI(TAG, "Скажи «Alexa», а після «Слухаю» — запитання");
    for (;;) {
        xSemaphoreTake(wake_sem, portMAX_DELAY);
        wakeword_set_enabled(false);  // мікрофон тепер читає Звернення
        one_utterance();
        vTaskDelay(pdMS_TO_TICKS(1500));
        display_show_idle();
        wakeword_set_enabled(true);
    }
}
