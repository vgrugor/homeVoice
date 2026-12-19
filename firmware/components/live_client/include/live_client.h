#pragma once

// З'єднання з Gemini Live (одна Сесія за раз).
//
// Відкриття асинхронне: після TLS і WebSocket клієнт сам шле setup, а коли сервер його прийме,
// прийде подія LIVE_EV_SETUP_DONE. Усі події ядра (live_event_t) і закриття (on_closed)
// викликаються з задачі WebSocket-клієнта, тож обробники мають повертатися швидко.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "live_core.h"

#ifdef __cplusplus
extern "C" {
#endif

// З'єднання закрилося — з будь-якої причини, рівно один раз на кожне live_client_connect.
// why = LIVE_CLOSE_NORMAL, якщо закрили ми самі (live_client_disconnect).
typedef void (*live_closed_cb_t)(void *ctx, live_close_t why);

typedef struct {
    const char *api_key;
    const char *voice;
    const char *language;
    const char *system_prompt;
    const char *function_declarations_json;
    live_event_cb_t on_event;
    live_closed_cb_t on_closed;
    void *ctx;
} live_client_config_t;

esp_err_t live_client_init(const live_client_config_t *config);

// Відкрити Сесію з моделлю model (напр. "gemini-3.8-live").
esp_err_t live_client_connect(const char *model);
// Закрити Сесію. on_closed прийде з LIVE_CLOSE_NORMAL.
void live_client_disconnect(void);
// Сервер прийняв setup і з'єднання ще живе.
bool live_client_ready(void);

// Шматок звуку з мікрофона: PCM 16 кГц моно 16 біт.
esp_err_t live_client_send_audio(const int16_t *pcm, size_t samples);
// Звуку більше не буде (кінець Звернення).
esp_err_t live_client_end_audio(void);
// Відповідь на виклик функції (LIVE_EV_TOOL_CALL): передати silent, respond і last із події.
// Відповіді на виклики одного toolCall збираються й ідуть одним повідомленням, коли прийде
// виклик із last; виклик із respond == false нічого не додає, лише може завершити групу.
esp_err_t live_client_send_tool_response(const char *id, const char *name, const char *result_json,
                                         bool silent, bool respond, bool last);

#ifdef __cplusplus
}
#endif
