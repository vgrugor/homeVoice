// Машина станів Звернення й Сесії (задача 08). Чиста логіка: на вхід — події від
// Слова активації, програвача, Gemini Live і годинника; на вихід — дії, які виконує
// решта прошивки. Без заліза й FreeRTOS, тож тести збирають її на комп'ютері.
//
// Час — мілісекунди від будь-якої точки відліку; машина лише порівнює моменти.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "live_core.h"

#ifdef __cplusplus
extern "C" {
#endif

// Тривалості з документа з вимогами та spec.md першого зрізу.
#define CONV_NO_SPEECH_MS      5000    // тиша після «Слухаю» → «Не розчула»
#define CONV_MAX_UTTERANCE_MS  15000   // найдовше Звернення
#define CONV_CONNECT_MS        10000   // з'єднання з Gemini Live не встановилось
#define CONV_REPLY_STALL_MS    20000   // сервер замовк посеред Відповіді
// Сесія закривається після 2 хв тиші. Сервер сам рве з'єднання рівно на 120 с,
// тож пристрій закриває його трохи раніше, щоб не ловити закриття посеред Звернення.
#define CONV_SESSION_IDLE_MS   110000

// ---------------------------------------------------------------- дії

typedef enum {
    CONV_PHRASE_LISTEN,         // «Слухаю» (програвач сам обирає варіант)
    CONV_PHRASE_HEARD,          // «Почула»
    CONV_PHRASE_NOT_HEARD,      // «Не розчула»
    CONV_PHRASE_NO_CONNECTION,  // «Немає зв'язку»
    CONV_PHRASE_QUOTA,          // «Я втомилась, спробуй пізніше»
} conv_phrase_t;

typedef enum {
    CONV_PHASE_LISTENING,
    CONV_PHASE_THINKING,
    CONV_PHASE_SPEAKING,
} conv_phase_t;

typedef enum {
    CONV_ACT_SHOW_IDLE,         // екран спокою
    CONV_ACT_SHOW_PHASE,        // .phase
    CONV_ACT_WAKE_WORD,         // .on: слухати Слово активації чи ні
    CONV_ACT_PLAY_PHRASE,       // .phrase: у чергу програвача
    CONV_ACT_PLAY_AUDIO,        // .audio: шматок Відповіді, у чергу програвача
    CONV_ACT_MIC_STREAM,        // .on: слати звук з мікрофона в Gemini Live чи ні
    CONV_ACT_END_AUDIO_STREAM,  // сказати серверу, що звуку більше не буде
    CONV_ACT_CONNECT,           // .model: відкрити Live-з'єднання (Сесію)
    CONV_ACT_DISCONNECT,        // закрити Live-з'єднання
} conv_action_type_t;

typedef struct {
    conv_action_type_t type;
    union {
        bool on;
        conv_phase_t phase;
        conv_phrase_t phrase;
        const char *model;
        struct { const uint8_t *pcm; size_t len; } audio;   // дійсне лише під час виклику
    };
} conv_action_t;

typedef void (*conv_action_cb_t)(void *ctx, const conv_action_t *action);

// ---------------------------------------------------------------- події

typedef enum {
    CONV_EV_WAKE_WORD,       // почуто «Alexa»
    CONV_EV_PLAYBACK_DONE,   // черга програвача спорожніла
    CONV_EV_LIVE_READY,      // з'єднання відкрито й сервер прийняв setup
    CONV_EV_SPEECH_STARTED,  // від ядра Gemini Live
    CONV_EV_SPEECH_ENDED,
    CONV_EV_AUDIO,           // .audio
    CONV_EV_REPLY_DONE,
    CONV_EV_CLOSED,          // .close: з'єднання закрилося або не відкрилося
} conv_event_type_t;

typedef struct {
    conv_event_type_t type;
    union {
        struct { const uint8_t *pcm; size_t len; } audio;
        live_close_t close;
    };
} conv_event_t;

// ---------------------------------------------------------------- машина

typedef enum {
    CONV_IDLE,        // спокій; Сесія може бути відкрита
    CONV_CUE_LISTEN,  // звучить «Слухаю» і/або відкривається з'єднання
    CONV_LISTENING,   // звук іде на сервер
    CONV_REPLYING,    // фразу почуто: «Почула», «думаю», «говорю»
    CONV_ERROR_CUE,   // звучить фраза помилки
} conv_state_t;

typedef struct {
    const char *primary_model;
    const char *fallback_model;
    conv_action_cb_t on_action;
    void *ctx;
} conv_config_t;

typedef struct {
    conv_config_t cfg;
    conv_state_t state;
    bool connected;        // Live-з'єднання відкрите й готове
    bool connecting;
    bool playing;          // у програвачі щось є
    bool cue_done;         // «Слухаю» вже відзвучало
    bool speech_started;
    bool audio_started;    // прийшов перший шматок Відповіді
    bool reply_done;
    int model;             // 0 — основна, 1 — резервна
    uint32_t deadline;     // поточний таймаут стану; 0 — немає
    uint32_t utterance_deadline;
    uint32_t session_deadline;
} conv_t;

void conv_init(conv_t *c, const conv_config_t *cfg);
void conv_handle(conv_t *c, const conv_event_t *e, uint32_t now_ms);
void conv_tick(conv_t *c, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
